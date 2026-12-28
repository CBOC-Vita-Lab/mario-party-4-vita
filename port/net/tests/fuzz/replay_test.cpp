/* L16, second pair of eyes (docs/REVIEW-NET-1223.md): two real consoles behind hdnet_auth.cpp and somebody on the same network who records every packet and plays it
 * back to either side, at any time, from any address, cut or bent, says hello under other keys from their addresses, and makes them lose and set up their link.
 * Rules: every message is delivered at most once, to the console it was for, under the sender's own key; and once the trouble stops both hear each other again.
 *   replay_test [seconds=20] [seed=1]     exit code 0: no rule broken */
#include "hdnet_tx.h"
#include <deque>
#include <set>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vector>
static uint64_t g_now, g_s; static uint64_t rn() { g_s ^= g_s << 13; g_s ^= g_s >> 7; g_s ^= g_s << 17; return g_s; } static int r(int n) { return (int)((rn() >> 20) % (uint64_t)n); }
extern "C" uint64_t hdnet_now_us(void) { return g_now; }
extern "C" void hdnet_sleep_us(unsigned) {}
namespace NpNet { bool SystemRandom(void*, void* o, size_t n) { for (size_t i = 0; i < n; i++) ((uint8_t*)o)[i] = (uint8_t)(rn() >> 24); return true; } }
typedef std::vector<uint8_t> V; struct P { HdnetAddr from; V b; };
struct Mem : HdTx { std::deque<P> in; std::deque<P> out; bool open(uint16_t) override { return true; } void close() override {}
    int send(const HdnetAddr& to, const void* d, size_t n) override { P p; p.from = to; p.b.assign((const uint8_t*)d, (const uint8_t*)d + n); out.push_back(p); return (int)n; }
    int broadcast(const void*, size_t n) override { return (int)n; }
    int recv(HdnetAddr* f, void* b, size_t cap) override { if (in.empty()) return 0; P p = in.front(); in.pop_front(); size_t n = p.b.size() < cap ? p.b.size() : cap; if (n) memcpy(b, p.b.data(), n); *f = p.from; return (int)n; }
    uint16_t local_port() const override { return 1; } const char* name() const override { return "mem"; } };
static HdnetAddr ad(int i) { HdnetAddr a; a.ip = 10u + (uint32_t)i; a.port = 5000; return a; }
struct Side { Mem* m; HdTx* t; std::set<uint64_t> got; uint64_t ident = 0; int n = 0; } s[2], x[4];
static uint64_t seq; static long total, replays, lost_live; static uint64_t born[2];
static int fail(const char* w, uint64_t seed) { printf("FAIL %s (seed %llu)\n", w, (unsigned long long)seed); return 1; }
static int drain(int i, uint64_t seed) { uint8_t b[1500]; HdnetAddr f; int n; while ((n = s[i].t->recv(&f, b, sizeof b)) > 0) { if (n != 17) continue; if (b[0] == 'X') continue; uint64_t q; memcpy(&q, b + 1, 8);
        if (b[0] != (i ? 'A' : 'B')) return fail("a message came back to its own sender", seed); if (!s[i].got.insert(q).second) return fail("a message was delivered twice", seed);
        const uint64_t id = s[i].t->last_ident(); if (!s[i].ident) s[i].ident = id; if (id != s[i].ident) return fail("another key was named as the sender", seed); s[i].n++; total++; } return 0; }
static void say(int i) { uint8_t b[17]; memset(b, 0, sizeof b); b[0] = i ? 'B' : 'A'; ++seq; memcpy(b + 1, &seq, 8); s[i].t->send(ad(1 - i), b, sizeof b); }
int main(int argc, char** argv) {
    const int sec = argc > 1 ? atoi(argv[1]) : 20; uint64_t seed = argc > 2 ? strtoull(argv[2], 0, 0) : 1; const time_t t0 = time(NULL); long rounds = 0;
    for (; time(NULL) - t0 < sec; seed++, rounds++) {
        g_s = seed * 0x9E3779B97F4A7C15ull | 1; g_now = 1000000; seq = 0; hdnet_set_passcode(r(2) ? "7391" : ""); std::vector<P> rec[2];
        for (Side& q : s) { q = Side(); q.m = new Mem; q.t = hdnet_tx_auth_wrap(q.m); q.t->open(1); } for (Side& q : x) { q = Side(); q.m = new Mem; q.t = hdnet_tx_auth_wrap(q.m); q.t->open(1); }
        for (int k = 0; k < 1500; k++) {
            g_now += (uint64_t)r(r(20) ? 60000 : 6000000); const int i = r(2);
            if (r(3)) say(i);
            const bool cutoff = (k / 100) % 3 == 1;   /* a third of the time the consoles do not hear each other, only the recorder */
            for (int j = 0; j < 2; j++) while (!s[j].m->out.empty()) { P p = s[j].m->out.front(); s[j].m->out.pop_front(); const int to = (int)p.from.ip - 10; p.from = ad(j); if (rec[1 - j].size() < 3000) rec[1 - j].push_back(p); if (to == 1 - j && !cutoff && r(12)) { if (r(6)) s[1 - j].m->in.push_back(p); else s[1 - j].m->in.push_front(p); } else if (to >= 2 && to < 6) x[to - 2].m->in.push_back(p); }
            if (r(2)) { const int v = r(2), src = r(5) ? v : 1 - v; if (!rec[src].empty()) { P p = rec[src][(size_t)r((int)rec[src].size())]; if (!r(4)) p.from = ad(r(6)); if (!r(8) && !p.b.empty()) p.b[(size_t)r((int)p.b.size())] ^= (uint8_t)(1 + r(255)); s[v].m->in.push_back(p); replays++; } }
            if (!r(3)) { const int q = r(4), v = r(2); uint8_t b[17] = {'X'}; x[q].t->send(ad(v), b, 17); while (!x[q].m->out.empty()) { P p = x[q].m->out.front(); x[q].m->out.pop_front(); p.from = r(3) ? ad(2 + q) : ad(1 - v); s[v].m->in.push_back(p); } uint8_t z[1500]; HdnetAddr f; while (x[q].t->recv(&f, z, sizeof z) > 0) {} }
            if (drain(0, seed) || drain(1, seed)) return 1;
        }
        const int a = s[0].n, b = s[1].n; for (int k = 0; k < 400; k++) { g_now += 50000; say(k & 1); for (int j = 0; j < 2; j++) while (!s[j].m->out.empty()) { P p = s[j].m->out.front(); s[j].m->out.pop_front(); const int to = (int)p.from.ip - 10; p.from = ad(j); if (to == 1 - j) s[1 - j].m->in.push_back(p); } if (drain(0, seed) || drain(1, seed)) return 1; }
        if (s[0].n == a || s[1].n == b) return fail("20 s after the trouble the consoles still do not hear each other", seed);
        for (Side& q : s) delete q.t; for (Side& q : x) delete q.t;
    }
    printf("replay: %ld rounds, %ld messages delivered once each, %ld recorded packets played back, no rule broken\n", rounds, total, replays); return 0;
}
