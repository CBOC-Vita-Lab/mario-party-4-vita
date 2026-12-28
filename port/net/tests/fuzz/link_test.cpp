/* A console speaks for itself only (docs/NETSEC.md H2): VLink drops a frame whose source address is not the one that belongs to its sender.  Also: a
 * passcode takes part in the key exchange (M7), and a flood of hellos does not make a flood of key work (L12).  Exit code = number that failed. */
#include "../../../include/port/game_id.h"
#include "vlink/vlink.h"
#include "hdnet_tx.h"
#include <deque>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
typedef std::vector<uint8_t> V;
static int bad;
static void check(bool ok, const char* id, const char* what) { printf("%s %-4s %s\n", ok ? "PASS" : "FAIL", id, what); bad += !ok; }

/* ---- H2 ---- */
static std::deque<std::pair<int, V>> g_q;
static uint32_t vip(void*) { return 0x0A000001u; }
static int snd(void*, const VLink::PeerAddr*, bool, const void*, size_t n) { return (int)n; }
static int rcv(void*, VLink::PeerAddr* f, void* b, size_t cap) { if (g_q.empty()) return 0; auto x = g_q.front(); g_q.pop_front(); size_t n = x.second.size() < cap ? x.second.size() : cap; memcpy(b, x.second.data(), n); memset(f, 0, sizeof *f); f->bytes[0] = (uint8_t)x.first; return (int)n; }
static void cls(void*) {}
static uint32_t owner(void*, const VLink::PeerAddr* f) { return f->bytes[0] == 9 ? 0 : 0x0A000001u + f->bytes[0]; }   /* slot 9: not a member */
static void p32(V& b, uint32_t v) { for (int i = 3; i >= 0; i--) b.push_back((uint8_t)(v >> (8 * i))); }
static void p16(V& b, unsigned v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); }
static V frame(uint32_t src) { V b; p32(b, GAME_VLINK_MAGIC_K); b.push_back(1); b.push_back(0); p16(b, 3); p32(b, 0x1234); p32(b, src); p32(b, 0x0A000001u); p16(b, 500); p16(b, 600); b.push_back(1); b.push_back(2); b.push_back(3); return b; }
static int deliver(bool bound, int slot, uint32_t src, uint32_t* got) {
    VLink::Link L; VLink::Backend be = {"test", 0, vip, snd, rcv, cls, 0, bound ? owner : 0};
    g_q.clear(); L.SetBackend(&be); L.SetFingerprint(0x1234); if (!L.Start()) return -9;
    int s = L.OpenSocket(); (void)L.Bind(s, 600);
    g_q.push_back({slot, frame(src)}); uint8_t b[64]; uint16_t port = 0; *got = 0;
    return L.RecvFrom(s, b, sizeof b, got, &port);
}

/* ---- M7, L12 ---- */
static uint64_t g_now = 1000000, g_s = 7;
extern "C" uint64_t hdnet_now_us(void) { return g_now; }
extern "C" void hdnet_sleep_us(unsigned) {}
namespace NpNet { bool SystemRandom(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) { g_s = g_s * 6364136223846793005ull + 1; ((uint8_t*)o)[i] = (uint8_t)(g_s >> 40); } return true; } }
struct Mem : HdTx { std::deque<V> in, out; HdnetAddr peer{}; bool open(uint16_t) override { return true; } void close() override {}
    int send(const HdnetAddr&, const void* d, size_t n) override { out.push_back(V((const uint8_t*)d, (const uint8_t*)d + n)); return (int)n; }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { if (in.empty()) return 0; V v = in.front(); in.pop_front(); size_t n = v.size() < cap ? v.size() : cap; memcpy(b, v.data(), n); *f = peer; return (int)n; }
    uint16_t local_port() const override { return 1; } const char* name() const override { return "mem"; } };
static int pull(HdTx* t) { uint8_t b[1500]; HdnetAddr f; int k = 0; while (t->recv(&f, b, sizeof b) > 0) k++; return k; }
/* two consoles with the codes a and b, each in its own process (the code is a setting of the whole process): how many datagrams the first one gets */
struct Sock : HdTx { int fd; HdnetAddr peer{}; bool open(uint16_t) override { return true; } void close() override {}
    int send(const HdnetAddr&, const void* d, size_t n) override { return (int)::send(fd, d, n, MSG_DONTWAIT); }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { ssize_t n = ::recv(fd, b, cap, MSG_DONTWAIT); if (n <= 0) return 0; *f = peer; return (int)n; }
    uint16_t local_port() const override { return 1; } const char* name() const override { return "sock"; } };
static int side(int fd, const char* code, uint32_t other, uint64_t seed) {
    g_s = seed; Sock* s = new Sock; s->fd = fd; s->peer.ip = other; s->peer.port = 1; hdnet_set_passcode(code);
    HdTx* T = hdnet_tx_auth_wrap(s); T->open(1); int got = 0;
    for (int i = 0; i < 60; i++) { T->send(s->peer, "x", 1); usleep(5000); got += pull(T); g_now += 60000; }
    delete T; return got > 250 ? 250 : got;
}
static int talk(const char* a, const char* b) {
    int fd[2]; if (socketpair(AF_UNIX, SOCK_DGRAM, 0, fd)) return -1;
    pid_t p = fork(); if (!p) { close(fd[0]); side(fd[1], b, 1, 99); _exit(0); }
    close(fd[1]); const int got = side(fd[0], a, 2, 7); int st; waitpid(p, &st, 0); close(fd[0]); return got;
}
static int flood() {   /* 200 hellos of new keys in one moment: how many are answered (= key work done) */
    Mem* m = new Mem; HdTx* A = hdnet_tx_auth_wrap(m); hdnet_set_passcode(""); A->open(1); g_now += 100000000;
    for (int i = 0; i < 200; i++) { V h(66, 0); h[0] = 0xE0; h[1] = 2; h[34] = 5; for (int k = 0; k < 32; k++) h[2 + (size_t)k] = (uint8_t)(i * 7 + k * 13 + 9); m->peer.ip = 100 + (uint32_t)i; m->peer.port = 5; m->in.push_back(h); pull(A); }
    int n = (int)m->out.size(); delete A; return n;
}
int main() {
    setvbuf(stdout, NULL, _IONBF, 0);
    uint32_t src = 0;
    check(deliver(true, 1, 0x0A000002u, &src) == 3 && src == 0x0A000002u, "H2", "a member's own frame arrives (control)");
    check(deliver(true, 2, 0x0A000002u, &src) < 0, "H2", "a member cannot send as another member that was not heard yet");
    check(deliver(true, 9, 0x0A000002u, &src) < 0, "H2", "nothing is taken from a slot without an address");
    check(deliver(false, 1, 0x0A000002u, &src) == 3, "H2", "a medium that cannot tell works as before (control)");
    check(talk("K7Q2", "K7Q2") > 10, "M7", "the same code connects (control)");
    check(talk("K7Q2", "K7Q3") == 0, "M7", "another code does not");
    const int n = flood(); printf("     (%d of 200 hellos answered)\n", n);
    check(n > 0 && n <= 8, "L12", "a flood of hellos is limited");
    printf("link: %d failed\n", bad); return bad;
}
