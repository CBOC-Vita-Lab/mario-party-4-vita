// GXV_SHARP2D (docs/GRAPHICS.md): the game's 2D art (scores, icons, letters, faces) is made for one texel a pixel of a 640x480 picture. On the 960x544 screen a
// texel is 1.26 x 1.13 pixels: read unfiltered (GX_NEAR, what many sprites ask for) some columns are two pixels wide and some one, so letters and outlines look
// chipped; read filtered they are even but soft. A texture the game marks as 2D art is therefore stored at twice its size, enlarged
// so that outlines stay sharp and slanted ones become smooth (Double), and read filtered. No fragment work is added (one fetch, as before).
//
// The mark: GXInitTexObjLOD's LOD bias of kMark (only on a texture without mip levels, where GX and vgx ignore the bias): it travels in the texture
// object's own register through the command stream, so it needs no side channel and no thread has to agree with another.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace vgx {
namespace sharp2d {

constexpr float kMark = 3.9375f; // (126 / 32: exact in the register's 1/32 levels, and not negative: GXInitTexObjLOD makes a negative one 0 on ARM; sprput.c)
constexpr uint32_t kMaxTexels = 320u * 408u, kMaxSide = 512u; // the message font is the largest wanted one; full-screen pictures stay as they are

extern std::atomic<int> g_on; // vgx_texcache.cpp; the player's setting, may change at any time

inline bool Marked(float lodBias, bool mipmap) { return !mipmap && lodBias == kMark; }
inline bool SizeOk(uint32_t w, uint32_t h) { return w >= 4 && h >= 4 && w <= kMaxSide && h <= kMaxSide && w * h <= kMaxTexels; }

// Colour of see-through texels: with GX_NEAR nobody ever saw it. Filtered it would show as a dark or coloured rim, so a texel of alpha 0 next to visible ones
// takes their mean colour. Its alpha stays 0. RGBA8 only (c = 4) or LA88 (c = 2): the last channel is the alpha.
inline void FillHidden(std::vector<uint8_t>& px, uint32_t w, uint32_t h, uint32_t c) {
    if (c < 2) return;
    const uint32_t a = c - 1;
    const std::vector<uint8_t> src = px;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const size_t i = (static_cast<size_t>(y) * w + x) * c;
            if (src[i + a]) continue;
            uint32_t sum[3] = {0, 0, 0}, n = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const int xx = static_cast<int>(x) + dx, yy = static_cast<int>(y) + dy;
                    if (xx < 0 || yy < 0 || xx >= static_cast<int>(w) || yy >= static_cast<int>(h)) continue;
                    const uint8_t* q = &src[(static_cast<size_t>(yy) * w + xx) * c];
                    if (!q[a]) continue;
                    for (uint32_t k = 0; k < a; ++k) sum[k] += q[k];
                    ++n;
                }
            if (n) for (uint32_t k = 0; k < a; ++k) px[i + k] = static_cast<uint8_t>((sum[k] + n / 2) / n);
        }
}

// Twice the size in both directions. An output texel is first the bilinear value at its place (a quarter of a texel off the source texel's centre: 9, 3, 3, 1
// sixteenths of the four around it), then moved away from the middle between the smallest and largest value of the 3x3 texels around it by kGain / 4 and kept
// between those two. Slanted outlines come out smooth instead of stepped, edges as sharp as the art's, flat areas and soft shades unchanged, and no value appears
// that the neighbourhood does not have (so no halo, and the channel ranges the shaders are chosen by stay true). All loops are over bytes: the compiler vectorises them.
constexpr int kGain = 7;
#if defined(__GNUC__) && !defined(__clang__)
#define VGX_SHARP2D_VEC __attribute__((optimize("O3")))
#else
#define VGX_SHARP2D_VEC
#endif
VGX_SHARP2D_VEC inline void Quarter(const uint8_t* __restrict p, const uint8_t* __restrict h, const uint8_t* __restrict v, const uint8_t* __restrict d,
                                    const uint8_t* __restrict lo, const uint8_t* __restrict hi, uint8_t* __restrict out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        const int16_t s = static_cast<int16_t>(p[i] * 9 + h[i] * 3 + v[i] * 3 + d[i]);   // x 16
        const int16_t m = static_cast<int16_t>((lo[i] + hi[i]) * 8);                     // x 16
        // m + (s - m) * kGain / 4, in sixteenths: |s - m| <= 2040, times 7 stays inside 16 bits
        int16_t r = static_cast<int16_t>((m + static_cast<int16_t>((s - m) * kGain) / 4 + 8) >> 4);
        r = r < lo[i] ? lo[i] : r;
        r = r > hi[i] ? hi[i] : r;
        out[i] = static_cast<uint8_t>(r);
    }
}
VGX_SHARP2D_VEC inline void MinMax3(const uint8_t* __restrict a, const uint8_t* __restrict b, const uint8_t* __restrict c, uint8_t* __restrict lo, size_t n, bool wantMax) {
    if (wantMax) for (size_t i = 0; i < n; ++i) { const uint8_t t = a[i] > b[i] ? a[i] : b[i]; lo[i] = t > c[i] ? t : c[i]; }
    else for (size_t i = 0; i < n; ++i) { const uint8_t t = a[i] < b[i] ? a[i] : b[i]; lo[i] = t < c[i] ? t : c[i]; }
}
inline void Double(const std::vector<uint8_t>& src, uint32_t w, uint32_t h, uint32_t c, std::vector<uint8_t>& out) {
    out.resize(static_cast<size_t>(w) * h * 4 * c);
    const size_t row = static_cast<size_t>(w) * c, pad = row + 2 * c;
    // three source rows with their edge texels repeated on both sides, and the smallest / largest of each texel's three in the row
    std::vector<uint8_t> buf(pad * 3 + row * 12);
    uint8_t* line[3] = {&buf[0], &buf[pad], &buf[pad * 2]};
    uint8_t* const rest = &buf[pad * 3];
    uint8_t* mn[3] = {rest, rest + row, rest + row * 2};
    uint8_t* mx[3] = {rest + row * 3, rest + row * 4, rest + row * 5};
    uint8_t *lo = rest + row * 6, *hi = rest + row * 7, *l0 = rest + row * 8, *r0 = rest + row * 9;
    auto load = [&](int k, uint32_t y) {
        const uint8_t* s = &src[static_cast<size_t>(y) * row];
        std::memcpy(line[k], s, c);
        std::memcpy(line[k] + c, s, row);
        std::memcpy(line[k] + c + row, s + row - c, c);
        MinMax3(line[k], line[k] + c, line[k] + 2 * c, mn[k], row, false);
        MinMax3(line[k], line[k] + c, line[k] + 2 * c, mx[k], row, true);
    };
    load(0, 0); load(1, 0); load(2, h > 1 ? 1 : 0);
    for (uint32_t y = 0; y < h; ++y) {
        MinMax3(mn[0], mn[1], mn[2], lo, row, false);
        MinMax3(mx[0], mx[1], mx[2], hi, row, true);
        const uint8_t* p = line[1] + c;
        for (int k = 0; k < 2; ++k) {
            const uint8_t* v = line[k ? 2 : 0] + c;
            Quarter(p, p - c, v, v - c, lo, hi, l0, row);
            Quarter(p, p + c, v, v + c, lo, hi, r0, row);
            uint8_t* d = &out[(static_cast<size_t>(y) * 2 + k) * row * 2];
            if (c == 4) for (uint32_t x = 0; x < w; ++x) { std::memcpy(d + x * 8, l0 + x * 4, 4); std::memcpy(d + x * 8 + 4, r0 + x * 4, 4); }
            else for (uint32_t x = 0; x < w; ++x) for (uint32_t b = 0; b < c; ++b) { d[(x * 2) * c + b] = l0[x * c + b]; d[(x * 2 + 1) * c + b] = r0[x * c + b]; }
        }
        std::swap(line[0], line[1]); std::swap(line[1], line[2]);
        std::swap(mn[0], mn[1]); std::swap(mn[1], mn[2]);
        std::swap(mx[0], mx[1]); std::swap(mx[1], mx[2]);
        load(2, std::min(y + 2, h - 1));
    }
}

} // namespace sharp2d
} // namespace vgx
