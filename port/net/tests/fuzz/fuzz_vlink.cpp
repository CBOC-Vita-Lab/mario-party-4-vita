/* Fuzzing of VLink (vendor/vlink/vlink.cpp): frames, fragments and the address table, fed by a fake backend.
 * Input = steps [kind][addr][len][data]: kind 0 raw, 1 frame with a right header, 2 fragment header + data, 3 a real frame cut in pieces, 4 time, 5 send. */
#include "../fuzz_common.h"
#include "../../../include/port/game_id.h"
#include "vlink/vlink.h"
#include <deque>
static std::deque<std::pair<int, Bytes>> g_q; static uint64_t g_t;
static uint32_t vip(void*) { return 0x0A000001u; }
static int snd(void*, const VLink::PeerAddr*, bool, const void*, size_t n) { return (int)n; }
static int rcv(void*, VLink::PeerAddr* f, void* b, size_t cap) { if (g_q.empty()) return 0; auto x = g_q.front(); g_q.pop_front(); size_t n = x.second.size() < cap ? x.second.size() : cap; if (n) memcpy(b, x.second.data(), n); memset(f, 0, sizeof *f); f->bytes[0] = (uint8_t)x.first; return (int)n; }
static void cls(void*) {}
static uint64_t clk(void*) { return g_t; }
static void p32(Bytes& b, uint32_t v) { for (int i = 3; i >= 0; i--) b.push_back((uint8_t)(v >> (8 * i))); }
static void p16(Bytes& b, unsigned v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); }
static Bytes frame(const uint8_t* d, size_t n, uint32_t src) { Bytes b; p32(b, GAME_VLINK_MAGIC_K); b.push_back(1); b.push_back(0); p16(b, (unsigned)n); p32(b, 0x1234); p32(b, src); p32(b, 0x0A000001u); p16(b, 500); p16(b, 600); b.insert(b.end(), d, d + n); return b; }
static void fuzz_one(const uint8_t* d, size_t n) {
    VLink::Link L; VLink::Backend be = {"fuzz", 0, vip, snd, rcv, cls, 0};
    g_q.clear(); g_t = 1000; if (n && (d[0] & 1)) be.maxFrame = 200;
    L.SetClock(clk, 0); L.SetBackend(&be); L.SetFingerprint(0x1234); if (!L.Start()) return;
    int s = L.OpenSocket(); (void)L.Bind(s, 600);
    size_t pos = 1; int guard = 0;
    while (pos + 3 <= n && guard++ < 300) {
        int k = d[pos] % 6, a = d[pos + 1]; size_t len = d[pos + 2]; pos += 3; if (len > n - pos) len = n - pos; const uint8_t* q = d + pos; pos += len;
        if (k == 0) g_q.push_back({a & 7, Bytes(q, q + len)});
        else if (k == 1) { Bytes f = frame(q, len, 0x0A000000u + (uint32_t)(a & 15)); if (a & 128) f[(size_t)a % f.size()] ^= 1; g_q.push_back({a >> 4 & 7, f}); }
        else if (k == 2) { Bytes f; p32(f, GAME_VLINK_MAGIC_F); f.insert(f.end(), q, q + len); g_q.push_back({a & 7, f}); }
        else if (k == 3) { Bytes w = frame(q, len, 0x0A000002u); size_t c = 1 + (size_t)(a & 63); unsigned cnt = (unsigned)((w.size() + c - 1) / c); for (unsigned i = 0; i < cnt && i < 10; i++) { Bytes f; p32(f, GAME_VLINK_MAGIC_F); p16(f, a); f.push_back((uint8_t)i); f.push_back((uint8_t)cnt); p16(f, (unsigned)(i * c)); p16(f, (unsigned)w.size()); size_t m = w.size() - i * c < c ? w.size() - i * c : c; f.insert(f.end(), w.begin() + (long)(i * c), w.begin() + (long)(i * c + m)); g_q.push_back({2, f}); } }
        else if (k == 4) g_t += (uint64_t)a * 20;
        else (void)L.SendTo(s, 0x0A000000u + (uint32_t)(a & 15), 600, q, len);
        L.Pump();
        uint8_t* out = (uint8_t*)malloc((size_t)(a & 31) + 1); uint32_t sv; uint16_t sp;
        for (int i = 0; i < 2; i++) { int r = L.RecvFrom(s, out, (size_t)(a & 31) + 1, &sv, &sp); if (r > (a & 31) + 1) abort(); }
        free(out);
    }
    VLink::Stats st = L.GetStats(); if (st.queueHighWater > 129) abort();
    L.Stop();
}
static std::vector<Bytes> make_seeds() {
    std::vector<Bytes> s; Bytes b = {0};
    auto st = [&](int k, int a, Bytes x) { b.push_back((uint8_t)k); b.push_back((uint8_t)a); b.push_back((uint8_t)x.size()); b.insert(b.end(), x.begin(), x.end()); };
    st(1, 0x12, Bytes(40, 1)); st(1, 0x22, Bytes(4, 2)); st(3, 30, Bytes(100, 3)); st(2, 1, Bytes{0, 9, 0, 2, 0, 0, 0, 60, 1, 2, 3}); st(4, 60, {}); st(5, 2, Bytes(200, 5)); st(0, 0, Bytes(24, 0)); st(1, 0x13, {});
    s.push_back(b); b[0] = 1; s.push_back(b); return s;
}
int main(int c, char** v) { if (!getenv("FUZZ_LOG")) { FILE* z = freopen("/dev/null", "w", stderr); (void)z; } return fuzz_main(c, v, "vlink", fuzz_one, make_seeds()); }
