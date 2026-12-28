/* The whole path: engine (mp5net_core.cpp) behind the real link encryption (hdnet_auth.cpp), and somebody hostile on the same network (docs/NETSEC.md, re-check).
 * Public party (no passcode).  Each check runs in its own process; exit code = number that failed. */
#include <deque>
#include <vector>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include <sanitizer/lsan_interface.h>
#define hdnet_tx_udp_create unused_udp_create
#define hdnet_tx_auth_wrap unused_auth_wrap
#define hdnet_set_passcode unused_set_passcode
#define SystemRandom UnusedRandom
#include "../fuzz_net_env.h"
#undef hdnet_tx_udp_create
#undef hdnet_tx_auth_wrap
#undef hdnet_set_passcode
#undef SystemRandom
extern "C" void hdnet_set_passcode(const char*);
HdTx* hdnet_tx_auth_wrap(HdTx*);
typedef std::vector<uint8_t> V;
static uint64_t g_seed = 88172645463325252ull;
namespace NpNet { bool SystemRandom(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) { g_seed ^= g_seed << 13; g_seed ^= g_seed >> 7; g_seed ^= g_seed << 17; ((uint8_t*)o)[i] = (uint8_t)(g_seed >> 24); } return true; } }

struct Out { HdnetAddr to; V b; };
static std::deque<Out> g_wire;   /* what the engine's console (the host) puts on the network */
struct WireTx : FuzzTx { int send(const HdnetAddr& a, const void* d, size_t n) override { Out o; o.to = a; o.b.assign((const uint8_t*)d, (const uint8_t*)d + n); g_wire.push_back(o); return (int)n; } };
HdTx* hdnet_tx_udp_create(void) { return new WireTx(); }

struct End : HdTx { std::deque<V> in; int at = 0; bool open(uint16_t) override { return true; } void close() override {}   /* `at`: the address its packets carry */
    int send(const HdnetAddr&, const void* d, size_t n) override { last.assign((const uint8_t*)d, (const uint8_t*)d + n); push(at, last); return (int)n; }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { if (in.empty()) return 0; V v = in.front(); in.pop_front(); size_t n = v.size() < cap ? v.size() : cap; memcpy(b, v.data(), n); *f = mock_addr(0); return (int)n; }
    uint16_t local_port() const override { return 1; } const char* name() const override { return "end"; } V last; };
struct Con { End* e; HdTx* t; int addr; uint32_t sess = 0; int got = 0; uint16_t ps = 0; };
static std::vector<Con*> g_con;
static Con* con(int addr) { Con* c = new Con; c->e = new End; c->e->at = c->addr = addr; c->t = hdnet_tx_auth_wrap(c->e); c->t->open(1); g_con.push_back(c); return c; }
static void run(int n) {   /* the network: what the host sends reaches whoever is at that address */
    for (int i = 0; i < n; i++) { settle(1);
        while (!g_wire.empty()) { Out o = g_wire.front(); g_wire.pop_front(); for (Con* c : g_con) if (mock_addr(c->addr).ip == o.to.ip && mock_addr(c->addr).port == o.to.port) c->e->in.push_back(o.b); }
        for (Con* c : g_con) { uint8_t b[1500]; HdnetAddr f; int k; while ((k = c->t->recv(&f, b, sizeof b)) > 0) { c->got++; if (k >= 28 && b[3] == 2) memcpy(&c->sess, b + 4, 4); } } }
}
static void say(Con* c, const V& v) { c->t->send(mock_addr(0), v.data(), v.size()); }
static void join(Con* c, int slot) { for (int i = 0; i < 20 && !c->sess; i++) { mock_join(slot, 1, "Guest"); V v = g_inq.back().b; g_inq.pop_back(); say(c, v); run(30); } if (!c->sess) exit(8); g_sess_in = c->sess; }
static V ping(int slot) { V o; static uint16_t n = 100; put_hdr(o, 6, slot, g_sess_in, n++); return o; }
static V app(int slot, uint8_t type) { mock_rel(slot, type, (const uint8_t*)"hi", 2); V v = g_inq.back().b; g_inq.pop_back(); return v; }
static int app_from(int slot) { uint8_t t, b[256]; int from = -1, n = 0; while (mp5net_app_recv_from(&t, b, sizeof b, &from) >= 0) if (from == slot) n++; return n; }
static void party() { mocks_reset(); hdnet_set_passcode(""); Mp5netConfig c = base_cfg(1); c.no_auth = 0; Mp5netCallbacks cb; cb.on_event = on_ev; cb.on_stall = on_stall_cb; cb.ud = NULL; if (mp5net_init(&c, &cb) != 0) exit(9); mp5net_lan_listen(1); mp5net_host(); run(3); }

static int t_control() { party(); Con* b = con(1); join(b, 1); say(b, app(1, 0x20)); run(5); return app_from(1) != 1; }
/* a machine sends console 1's own hello and one of its recorded packets from another address: console 1 must stay where it is */
static int t_replay_moves() {
    party(); Con* b = con(1); join(b, 1); b->t->send(mock_addr(9), "x", 1); const V hello = b->e->last; if (hello.empty() || hello[0] != 0xE0) return 7;
    say(b, ping(1)); const V rec = b->e->last; if (rec[0] != 0xE1) return 7; run(5); (void)app_from(1);
    push(7, hello); run(5); push(7, rec); run(5); Mp5netConsoleInfo ci; mp5net_console_info(1, &ci); return ci.addr.ip != mock_addr(1).ip || ci.addr.port != mock_addr(1).port; }
/* console 1 is quiet for 4 s (a long load); a guest with another key says hello with console 1's address and then speaks as console 1 */
static int t_quiet_taken() {
    party(); Con* b = con(1); join(b, 1); Con* c = con(2); join(c, 2); for (int i = 0; i < 8; i++) { say(c, ping(2)); run(100); } (void)app_from(1);
    b->addr = 99;   /* it is loading: it answers nothing */
    Con* x = con(1); const V a = app(1, 0x20); for (int i = 0; i < 12; i++) { say(x, a); run(25); }   /* the same message again and again, as the engine does */
    return app_from(1) > 0; }

struct T { const char* id; const char* what; int (*fn)(); };
static const T kT[] = {{"--", "a guest joins over the encrypted link and is heard (control)", t_control}, {"H4", "console 1 does not move on its own recorded packets", t_replay_moves},
    {"H5", "another key does not speak for a console that was quiet for 4 s", t_quiet_taken}};
int main() {
    __lsan_disable(); int bad = 0;
    for (const T& t : kT) {
        fflush(stdout); pid_t p = fork();
        if (!p) { alarm(60); _exit(t.fn()); }
        int st = 0; waitpid(p, &st, 0); const bool ok = WIFEXITED(st) && WEXITSTATUS(st) == 0; bad += !ok;
        printf("%s %-4s %s (%s %d)\n", ok ? "PASS" : "FAIL", t.id, t.what, WIFEXITED(st) ? "exit" : "signal", WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
    }
    printf("adversary: %d of %zu failed\n", bad, sizeof kT / sizeof kT[0]); return bad;
}
