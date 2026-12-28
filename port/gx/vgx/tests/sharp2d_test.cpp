// vgx_sharp2d.h and vgx_automip.h (docs/GRAPHICS.md): properties of the doubled 2D art and of the cut-out levels, against plain reference code.
//   port/gx/vgx/tests/run_sharp2d_test.sh
#include "../vgx/src/vgx_sharp2d.h"
#include "../vgx/src/vgx_automip.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
using namespace vgx;
static int bad = 0;
#define CHECK(x) do { if (!(x)) { ++bad; std::printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)
static uint32_t rnd() { static uint32_t s = 1; s = s * 1664525u + 1013904223u; return s >> 8; }

static void Reference(const std::vector<uint8_t>& s, int w, int h, int c, std::vector<uint8_t>& o) {
    o.assign(size_t(w) * h * 4 * c, 0);
    auto at = [&](int x, int y, int k) { x = std::min(std::max(x, 0), w - 1); y = std::min(std::max(y, 0), h - 1); return int(s[(size_t(y) * w + x) * c + k]); };
    for (int y = 0; y < 2 * h; ++y) for (int x = 0; x < 2 * w; ++x) for (int k = 0; k < c; ++k) {
        const int sx = x / 2, sy = y / 2, dx = x & 1 ? 1 : -1, dy = y & 1 ? 1 : -1;
        int lo = 255, hi = 0;
        for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) { lo = std::min(lo, at(sx + i, sy + j, k)); hi = std::max(hi, at(sx + i, sy + j, k)); }
        const int v = 9 * at(sx, sy, k) + 3 * at(sx + dx, sy, k) + 3 * at(sx, sy + dy, k) + at(sx + dx, sy + dy, k), m = (lo + hi) * 8;
        o[(size_t(y) * 2 * w + x) * c + k] = uint8_t(std::min(hi, std::max(lo, (m + (v - m) * sharp2d::kGain / 4 + 8) >> 4)));
    }
}
int main() {
    for (int t = 0; t < 300; ++t) {
        const int w = 4 + rnd() % 60, h = 4 + rnd() % 40, c = t % 3 == 0 ? 1 : t % 3 == 1 ? 2 : 4;
        std::vector<uint8_t> s(size_t(w) * h * c), a, b;
        const int kind = t % 4;
        for (auto& v : s) v = kind == 0 ? uint8_t(rnd()) : kind == 1 ? uint8_t(rnd() & 1 ? 255 : 0) : kind == 2 ? 77 : uint8_t(100 + rnd() % 8);
        sharp2d::Double(s, w, h, c, a);
        Reference(s, w, h, c, b);
        CHECK(a == b);
        if (kind == 2) for (uint8_t v : a) CHECK(v == 77);
    }
    {   // hidden texels take the colour beside them, visible ones and every alpha stay
        std::vector<uint8_t> p = {9, 9, 9, 0, 200, 100, 50, 255, 9, 9, 9, 0, 9, 9, 9, 0};
        sharp2d::FillHidden(p, 4, 1, 4);
        CHECK((p == std::vector<uint8_t>{200, 100, 50, 0, 200, 100, 50, 255, 200, 100, 50, 0, 9, 9, 9, 0}));
    }
    {   // a cut-out keeps its share of visible texels and never gets an alpha above level 0's; a soft edge is left alone
        std::vector<std::vector<uint8_t>> lv(2);
        lv[0].assign(16 * 16 * 4, 0); lv[1].assign(8 * 8 * 4, 0);
        for (int i = 0; i < 256; ++i) lv[0][i * 4 + 3] = (i % 3) ? 0 : 200;
        for (int i = 0; i < 64; ++i) lv[1][i * 4 + 3] = uint8_t(20 + i);
        automip::Coverage(lv);
        int n = 0; for (int i = 0; i < 64; ++i) { n += lv[1][i * 4 + 3] >= 128; CHECK(lv[1][i * 4 + 3] <= 200); }
        CHECK(n >= 18 && n <= 25);
        for (int i = 0; i < 256; ++i) lv[0][i * 4 + 3] = uint8_t(i);
        const auto keep = lv[1]; automip::Coverage(lv); CHECK(lv[1] == keep);
    }
    CHECK(sharp2d::SizeOk(320, 408) && !sharp2d::SizeOk(640, 480) && sharp2d::Marked(126 / 32.0f, false) && !sharp2d::Marked(126 / 32.0f, true) && !sharp2d::Marked(0, false));
    std::vector<uint8_t> s(256 * 256 * 4), o; for (auto& v : s) v = uint8_t(rnd());
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) sharp2d::Double(s, 256, 256, 4, o);
    std::printf("doubling: %.1f ns a source texel on this machine\n", std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / (20.0 * 65536));
    std::printf(bad ? "sharp2d: %d FAILED\n" : "sharp2d: all pass\n", bad);
    return bad != 0;
}
