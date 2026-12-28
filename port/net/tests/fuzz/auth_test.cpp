/* hdnet_auth: a console that comes back must not bring the old key stream or old packets back (docs/NETSEC.md M6). Exit code = number that failed. */
#include "hdnet_tx.h"
#include "vlink/online/third_party/monocypher/monocypher.h"
#include <deque>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <sanitizer/lsan_interface.h>
static uint64_t g_now = 1000000, g_s = 7;
extern "C" uint64_t hdnet_now_us(void) { return g_now; }
extern "C" void hdnet_sleep_us(unsigned) {}
namespace NpNet { bool SystemRandom(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) { g_s = g_s * 6364136223846793005ull + 1; ((uint8_t*)o)[i] = (uint8_t)(g_s >> 40); } return true; } }
typedef std::vector<uint8_t> V;
struct Mem : HdTx { std::deque<V> in, out; HdnetAddr peer; bool open(uint16_t) override { return true; } void close() override {}
    int send(const HdnetAddr&, const void* d, size_t n) override { out.push_back(V((const uint8_t*)d, (const uint8_t*)d + n)); return (int)n; }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { if (in.empty()) return 0; V v = in.front(); in.pop_front(); size_t n = v.size() < cap ? v.size() : cap; memcpy(b, v.data(), n); *f = peer; return (int)n; }
    uint16_t local_port() const override { return 1; } const char* name() const override { return "mem"; } };
static int pull(HdTx* t) { uint8_t b[1500]; HdnetAddr f; int k = 0, n; while ((n = t->recv(&f, b, sizeof b)) > 0) k++; return k; }
static void link(Mem* a, HdTx* A, Mem* b, HdTx* B, const HdnetAddr& aa, const HdnetAddr& ab) { for (int i = 0; i < 6; i++) { A->send(ab, "x", 1); B->send(aa, "x", 1); g_now += 200000; b->in.swap(a->out); a->out.clear(); a->in.swap(b->out); b->out.clear(); pull(A); pull(B); } a->out.clear(); b->out.clear(); }
int main() { setvbuf(stdout, NULL, _IONBF, 0); __lsan_disable();   /* the two links live until the end */
    HdnetAddr aa, ab; aa.ip = 1; aa.port = 1; ab.ip = 2; ab.port = 2; hdnet_set_passcode("");
    Mem *ia = new Mem, *ib = new Mem; ia->peer = ab; ib->peer = aa; HdTx *A = hdnet_tx_auth_wrap(ia), *B = hdnet_tx_auth_wrap(ib); A->open(1); B->open(1);
    link(ia, A, ib, B, aa, ab);
    std::vector<V> seen; const char msg[] = "the same sixteen"; for (int i = 0; i < 40; i++) { A->send(ab, msg, 16); if (!ia->out.empty()) { seen.push_back(ia->out.back()); ia->out.clear(); } }
    B->send(aa, "secret", 6); V rec = ib->out.empty() ? V() : ib->out.back(); ib->out.clear(); if (rec.empty() || rec[0] != 0xE1 || seen.empty()) { printf("setup failed\n"); return 9; }
    ia->in.push_back(rec); const int first = pull(A);
    /* B is quiet for 4 s, a third machine says hello from B's address, then 4 s later B says hello again */
    uint8_t sk[32], pk[32]; memset(sk, 9, 32); crypto_x25519_public_key(pk, sk); V h(66, 0); h[0] = 0xE0; h[1] = 2; h[34] = 5; memcpy(&h[2], pk, 32); g_now += 4000000; ia->in.push_back(h); pull(A);
    g_now += 4000000; Mem* ic = ib; ic->out.clear(); { HdnetAddr na = aa; na.port = 77; B->send(na, "x", 1); } V hb = ic->out.empty() ? V() : ic->out.back(); if (hb.empty() || hb[0] != 0xE0) { printf("setup failed (hello)\n"); return 9; } ia->in.push_back(hb); pull(A);
    ia->out.clear(); int reuse = 0; for (int i = 0; i < 60; i++) { A->send(ab, msg, 16); if (ia->out.empty()) continue; for (const V& v : seen) if (v == ia->out.back()) reuse = 1; ia->out.clear(); }
    ia->in.push_back(rec); const int again = pull(A);
    /* L16: B's link is pushed out by strangers who prove their keys (24 and more), then its own old hello and its recorded packet come again */
    const V oldh = hb; int l16 = 0, live = 0;
    { B->send(aa, "x", 1); link(ia, A, ib, B, aa, ab); B->send(aa, "secret2", 7); V r2 = ib->out.empty() ? V() : ib->out.back(); ib->out.clear(); ia->in.push_back(r2); const int ok = pull(A);
      for (int k = 0; k < 40; k++) { Mem* m = new Mem; HdTx* M = hdnet_tx_auth_wrap(m); M->open(1); HdnetAddr am; am.ip = 50 + (uint32_t)k; am.port = 9; m->peer = aa; g_now += 1500000;
          for (int j = 0; j < 3; j++) { M->send(aa, "x", 1); ia->peer = am; for (V& v : m->out) ia->in.push_back(v); m->out.clear(); pull(A); A->send(am, "x", 1); for (V& v : ia->out) m->in.push_back(v); ia->out.clear(); pull(M); } }
      ia->peer = ab; ia->out.clear(); for (int j = 0; j < 4; j++) { ia->in.push_back(oldh); pull(A); g_now += 600000; ia->in.push_back(r2); l16 += pull(A); ia->in.push_back(rec); l16 += pull(A); }
      if (ok != 1) l16 = 100;
      g_now += 20000000; for (int j = 0; j < 4; j++) link(ia, A, ib, B, aa, ab);   /* 5 s */ B->send(aa, "again", 5); for (V& v : ib->out) ia->in.push_back(v); ib->out.clear(); live = pull(A); }
    printf("%s L16  recorded packets stay closed after 40 strangers took the places (%d opened)\n%s L16  the console itself comes back (%d)\n", l16 ? "FAIL" : "PASS", l16, live >= 1 ? "PASS" : "FAIL", live);
    /* one old hello must not set off a chain of hellos between two consoles */
    int storm = 0; { ia->out.clear(); ib->out.clear(); ia->in.push_back(oldh); for (int j = 0; j < 40; j++) { g_now += 600000; pull(A); storm += (int)ia->out.size(); for (V& v : ia->out) ib->in.push_back(v); ia->out.clear(); pull(B); storm += (int)ib->out.size(); for (V& v : ib->out) ia->in.push_back(v); ib->out.clear(); } }
    printf("%s L16  one old hello is answered at most twice (%d packets)\n", storm <= 3 ? "PASS" : "FAIL", storm);
    printf("%s M6   no packet counter is used twice under one key\n%s M6   a recorded packet is not accepted again (first time %d, again %d)\n", reuse ? "FAIL" : "PASS", first == 1 && again == 0 ? "PASS" : "FAIL", first, again);
    return reuse + !(first == 1 && again == 0) + (l16 != 0) + (live < 1) + (storm > 3);
}
