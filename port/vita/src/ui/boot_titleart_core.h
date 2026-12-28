// SPDX-License-Identifier: GPL-3.0-or-later
// Mario Party 4 Vita: the parts of the home-screen picture worker (boot_titleart.cpp) without console calls, so the host test runs them as they are:
// names, sizes and places of the pictures, when they have to be made again, and the backdrop of the Settings screen.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "port/title_art_png.h"  // Mem, Palette, Quantize, EncodePng8, PngBound, detail::Crc32 (game-independent)

namespace mp5::titleart {

using port::titleart::Mem;
using port::titleart::Palette;
using port::titleart::PngBound;
using port::titleart::Quantize;
using port::titleart::EncodePng8;
namespace detail {
using namespace port::titleart::detail;
}

constexpr int kW = 960, kH = 544;
constexpr size_t kRgbaBytes = size_t(kW) * kH * 4;
constexpr int kPictureVersion = 2;       // raise when the pictures, or the way they reach the home screen, change
constexpr const char* kArtDir = "ux0:data/mp4/art";
constexpr const char* kTitlePath = "ux0:data/mp4/art/title.rgba";  // the title picture, 960x544, bytes R, G, B, 255
constexpr const char* kLivePath = "ux0:data/mp4/art/live.rgba";    // its LiveArea cuts one after the other: 840x500, 280x158, 128x128
constexpr const char* kWinPath = "ux0:data/mp4/art/win.bin";        // the disc's message window, for the screens before the disc is open
constexpr const char* kShippedDir = "ux0:data/mp4/art/shipped";    // copies of the four pictures the package came with, to put back
constexpr const char* kLiveDir = "ur0:temp/mp4_live";              // (not on the card: right after an installation it keeps writes waiting for seconds) a whole LiveArea folder (template.xml, bg0.png, startup.png) to hand to the home screen
constexpr const char* kStampPath = "ux0:data/mp4/art/title.ver";
constexpr const char* kDefaultTitleId = "MP4V00001";  // GAME_TITLE_ID in port/include/port/game_id.h

// Backdrop for the Settings screen: half the display, opaque RGBA bytes (R, G, B, 255).
constexpr int kBackdropW = 480, kBackdropH = 272;
constexpr size_t kBackdropBytes = size_t(kBackdropW) * kBackdropH * 4;
inline void BuildBackdrop(const uint8_t* rgba, uint8_t* out) {
    for (int y = 0; y < kBackdropH; ++y)
        for (int x = 0; x < kBackdropW; ++x) {
            const uint8_t* p = rgba + (size_t(y) * 2 * kW + size_t(x) * 2) * 4;
            uint8_t* d = out + (size_t(y) * kBackdropW + x) * 4;
            for (int c = 0; c < 3; ++c) d[c] = uint8_t((p[c] + p[c + 4] + p[c + kW * 4] + p[c + kW * 4 + 4] + 2) >> 2);
            d[3] = 255;
        }
}
// Brightness (out of 256) a screen with light text draws the backdrop at on screen row `y` (0..543): dim everywhere, darker from the
// header down through the rows, easing back at the bottom edge.
inline unsigned BackdropDim(unsigned y) {
    constexpr unsigned outer = 96, inner = 62, rampStart = 16, rampEnd = 48, tailStart = 490, tailEnd = 530;
    if (y <= rampStart) return outer;
    if (y < rampEnd) return outer - (outer - inner) * (y - rampStart) / (rampEnd - rampStart);
    if (y < tailStart) return inner;
    if (y < tailEnd) return inner + (outer - inner) * (y - tailStart) / (tailEnd - tailStart);
    return outer;
}

// ---- the four pictures
enum Picture { kPic0, kBackground, kStartup, kIcon, kPictureCount };   // the order of bootui_compose_title's places
constexpr long kLiveBytes = (840L * 500 + 280L * 158 + 128L * 128) * 4;
inline void PictureSource(int which, int& w, int& h, long& offset) {   // offset: in title.rgba for pic0, else in live.rgba
    static const long at[kPictureCount][3] = {{kW, kH, 0}, {840, 500, 0}, {280, 158, 840L * 500 * 4}, {128, 128, (840L * 500 + 280L * 158) * 4}};
    w = int(at[which][0]); h = int(at[which][1]); offset = at[which][2];
}
inline void Target(int which, const char* titleId, char (&out)[96]) {   // the names template.xml uses
    static const char* const name[kPictureCount] = {"pic0.png", "livearea/contents/bg0.png", "livearea/contents/startup.png", "icon0.png"};
    std::snprintf(out, sizeof out, "ur0:appmeta/%s/%s", titleId, name[which]);
}
// The same picture inside the installed package (app0:) and its copy in kShippedDir.
inline void Shipped(int which, char (&package)[96], char (&copy)[96]) {
    static const char* const in[kPictureCount] = {"pic0.png", "livearea/contents/bg0.png", "livearea/contents/startup.png", "icon0.png"};
    static const char* const as[kPictureCount] = {"pic0.png", "bg0.png", "startup.png", "icon0.png"};
    std::snprintf(package, sizeof package, "app0:sce_sys/%s", in[which]);
    std::snprintf(copy, sizeof copy, "%s/%s", kShippedDir, as[which]);
}
inline bool ValidTitleId(const char* id) {
    if (!id || std::strlen(id) != 9) return false;
    for (int i = 0; i < 9; ++i)
        if (!((id[i] >= 'A' && id[i] <= 'Z') || (id[i] >= '0' && id[i] <= '9'))) return false;
    return true;
}

// ---- when
struct Stamp { int picture = 0; uint32_t sum = 0; };   // what was written last, and the icon the shell had right after
inline bool ParseStamp(const char* text, Stamp& out) {
    unsigned sum = 0;
    int p = 0;
    out = Stamp{};
    if (!text || std::sscanf(text, "MP4ART picture=%d sum=%x", &p, &sum) != 2) return false;
    out.picture = p; out.sum = sum;
    return true;
}
inline int FormatStamp(const Stamp& s, char* out, size_t size) { return std::snprintf(out, size, "MP4ART picture=%d sum=%08x\n", s.picture, unsigned(s.sum)); }
struct BubbleSum {
    uint32_t crc = 0;
    void File(const uint8_t* data, long length) {
        const uint32_t n = length < 0 ? 0xFFFFFFFFu : uint32_t(length);
        const uint8_t head[4] = {uint8_t(n >> 24), uint8_t(n >> 16), uint8_t(n >> 8), uint8_t(n)};
        crc = detail::Crc32(head, 4, crc);
        if (length > 0 && data) crc = detail::Crc32(data, size_t(length), crc);
    }
};
inline bool NeedsPictures(bool haveArt, const Stamp& stamp, uint32_t sum) { return haveArt && (stamp.picture != kPictureVersion || stamp.sum != sum); }
enum class Job { kNone, kWrite, kPutBack };
inline Job Decide(bool wanted, bool haveArt, const Stamp& stamp, uint32_t sum) {
    if (!wanted) return stamp.picture != 0 ? Job::kPutBack : Job::kNone;   // a stamp means: ours are there
    return NeedsPictures(haveArt, stamp, sum) ? Job::kWrite : Job::kNone;
}

}  // namespace mp5::titleart
