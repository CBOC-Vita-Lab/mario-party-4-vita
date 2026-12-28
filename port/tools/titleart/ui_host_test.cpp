// SPDX-License-Identifier: GPL-3.0-or-later
// Draws every start-up, waiting and message screen on the host, with the code the console runs.
//   ui_host_test OUTDIR                     our own look (what a console without a disc shows) and the four LiveArea pictures of the package
//   ui_host_test OUTDIR win.bin title.bin   the look from a player's disc; OUTDIR must be outside git
// Build and run: port/tools/titleart/build_ui_host_test.sh
#include "ui/boot.h"
#include "ui/boot_ctl.h"
#include "ui/boot_titleart_core.h"
#include "disc/mp5_dprep.h"
#include "disc/mp5_dcodec.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static std::string g_out;
static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { ++g_fail; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static void write_ppm(const std::string& name, const uint32_t* px, int w, int h) {
    FILE* f = std::fopen((g_out + "/" + name + ".ppm").c_str(), "wb");
    if (!f) return;
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; ++i) { unsigned char c[3] = {uint8_t(px[i]), uint8_t(px[i] >> 8), uint8_t(px[i] >> 16)}; std::fwrite(c, 1, 3, f); }
    std::fclose(f);
}
static std::vector<uint8_t> slurp(const char* p) {
    std::vector<uint8_t> v;
    if (FILE* f = std::fopen(p, "rb")) { uint8_t b[65536]; size_t n; while ((n = std::fread(b, 1, sizeof b, f)) > 0) v.insert(v.end(), b, b + n); std::fclose(f); }
    return v;
}
static std::vector<uint32_t> g_px(size_t(BOOTUI_W) * BOOTUI_H);
static void shot(const char* name, BootUiModel m, int pictures = 40) {   // plays up to the wanted moment: windows open, pictures melt
    const double t = m.t;
    for (int i = pictures; i > 0; --i) { m.t = t - (i - 1) / 60.0; bootui_compose(g_px.data(), &m); }
    write_ppm(name, g_px.data(), BOOTUI_W, BOOTUI_H);
}
static BootUiModel model(int mode, double t) { BootUiModel m; std::memset(&m, 0, sizeof m); m.mode = mode; m.t = t; return m; }

static void damaged_files(const std::vector<uint8_t>& win, const std::vector<uint8_t>& title) {   // whatever is in the file, nothing may be read or written outside
    std::vector<uint32_t> out(size_t(BOOTUI_W) * BOOTUI_H);
    unsigned seed = 1;
    int used = 0;
    for (int i = 0; i < 60; ++i) {
        std::vector<uint8_t> v = i & 1 ? title : win;
        if (i % 3 == 0) v.resize(v.size() * (i + 1) / 80);
        for (int k = 0; k < 40; ++k) { seed = seed * 1664525u + 1013904223u; const size_t at = k < 20 ? (seed >> 8) % 200 : (seed >> 8) % (v.size() ? v.size() : 1); if (at < v.size()) v[at] = uint8_t(seed >> 3); }
        if (i & 1) { used += bootui_compose_title(v.data(), uint32_t(v.size()), 3, out.data()); bootui_compose_title(nullptr, 0, 0, nullptr); }
        else if (!bootui_has_disc_look()) used += bootui_set_disc_win(v.data(), uint32_t(v.size()));
    }
    std::printf("damaged files: 60 tried, %d still usable, no crash\n", used);
}

int main(int argc, char** argv) {
    g_out = argc > 1 ? argv[1] : "/tmp/mp4ui";
    const bool disc = argc > 3;
    BootUiModel m;
    if (disc) {
        const auto win = slurp(argv[2]), title = slurp(argv[3]);
        if (argc > 4) { damaged_files(win, title); return 0; }
        CHECK(bootui_set_disc_win(win.data(), uint32_t(win.size())) == 1, "win.bin not usable");
        m = model(0, .5); m.progress = .10f;
        bootui_compose(g_px.data(), &m);
        auto* t = static_cast<uint32_t*>(std::malloc(size_t(BOOTUI_W) * BOOTUI_H * 4));
        CHECK(bootui_compose_title(title.data(), uint32_t(title.size()), 0, t) == 1, "title.bin not usable");
        bootui_give_title(t);
        m = model(0, 1.); m.progress = .22f; shot("01b_start_melting", m, 12);
    }
    static const char* const live[4] = {"live_pic0", "live_bg0", "live_startup", "live_icon0"};
    static const int size[4][2] = {{960, 544}, {840, 500}, {280, 158}, {128, 128}};
    const auto title = disc ? slurp(argv[3]) : std::vector<uint8_t>();
    for (int i = 0; i < 4; ++i) {
        std::vector<uint32_t> p(size_t(size[i][0]) * size[i][1]);
        if (disc) CHECK(bootui_compose_title(title.data(), uint32_t(title.size()), i, p.data()) == 1, "place %d", i);
        else bootui_draw_party(p.data(), size[i][0], size[i][1], i);
        write_ppm(live[i], p.data(), size[i][0], size[i][1]);
        // the console's own PNG writer on the same pixels
        std::vector<uint8_t> rgb(p.size() * 3), idx(p.size()), png(mp5::titleart::PngBound(size[i][0], size[i][1]));
        for (size_t k = 0; k < p.size(); ++k) { rgb[k * 3] = uint8_t(p[k]); rgb[k * 3 + 1] = uint8_t(p[k] >> 8); rgb[k * 3 + 2] = uint8_t(p[k] >> 16); }
        mp5::titleart::Palette pal; size_t len = 0;
        const bool ok = mp5::titleart::Quantize(rgb.data(), size[i][0], size[i][1], idx.data(), pal) && mp5::titleart::EncodePng8(idx.data(), size[i][0], size[i][1], pal, png.data(), png.size(), len);
        CHECK(ok, "png %d", i);
        if (FILE* f = std::fopen((g_out + "/" + live[i] + "_console.png").c_str(), "wb")) { std::fwrite(png.data(), 1, len, f); std::fclose(f); }
    }
    bootui_compose_title(nullptr, 0, 0, nullptr);
    m = model(0, 1.9); m.progress = .22f; shot("01_start", m);
    m = model(0, 3.3); m.progress = .66f; shot("02_start_later", m);
    m = model(0, 20.1); m.progress = .52f; m.label = "Getting everything ready for the party."; m.sub = "This long wait comes only once."; shot("03_first_start", m);
    m = model(0, 40.); m.progress = .84f; m.hint = 1; shot("04_start_slow", m);
    m = model(0, .15); m.progress = -1.f; m.fade = 120; shot("05_wait_fading_in", m, 1);
    m = model(0, 2.2); m.progress = -1.f; shot("06_wait", m);
    m = model(0, 12.); m.progress = -1.f; m.hint = 1; shot("07_wait_long", m);
    m = model(0, .15); m.progress = -1.f; m.fade = 120; m.fade_white = 1; shot("08_wait_from_white", m, 1);
    struct E { int err, cont, report; const char* detail; const char* name; };
    static const E errs[] = {
        {BUI_ERR_NO_DISC, 0, 0, "looked in ux0:data/mp4 and ux0:download", "no_disc"}, {BUI_ERR_BAD_DISC, 0, 0, "MarioParty4.iso", "bad_disc"},
        {BUI_ERR_WRONG_REV, 0, 0, "MarioParty4-Europe.rvz", "other_region"}, {BUI_ERR_DISC_TRUNCATED, 0, 0, "MarioParty4.iso", "incomplete"},
        {BUI_ERR_DISC_DAMAGED, 0, 0, "MarioParty4.rvz", "damaged"}, {BUI_ERR_NO_COMPILER, 1, 0, "", "one_file"}, {BUI_ERR_SAVE, 1, 0, "", "save"},
        {BUI_ERR_NEED_OC, 1, 0, "ARM clock measures 444 MHz", "recommend"}, {BUI_ERR_SAFE_START, 1, 0, "", "safe_start"}, {BUI_ERR_NO_AUDIO, 1, 0, "", "no_sound"},
        {BUI_ERR_DISC_READ, 1, 0, "", "card_out"}, {BUI_ERR_STUCK, 1, 1, "", "stuck"}, {BUI_ERR_FREEZE, 1, 1, "", "close_testbuild_only"}, {BUI_ERR_OUT_OF_MEMORY, 0, 1, "", "memory"},
        {BUI_ERR_FATAL, 0, 1, "objmain.c:512: overlay not found", "stopped"}, {BUI_ERR_FATAL, 0, 2, "objmain.c:512: overlay not found", "stopped_sent"},
    };
    bootui_set_disc_id("GMPP01");
    int n = 10;
    for (const E& e : errs) {
        m = model(1, 1.4); m.err = e.err; m.can_continue = e.cont; m.report = e.report; m.detail = e.detail;
        char name[64]; std::snprintf(name, sizeof name, "%02d_%s", n++, e.name);
        shot(name, m);
    }
    m = model(1, .1); m.err = BUI_ERR_SAVE; m.can_continue = 1; shot("30_window_opening", m, 7);
    // the disc preparation, through its own state machine
    Mp5PrepIn in; Mp5PrepDecision dec; Mp5PrepOps ops; Mp5Prep prep; BootUiPanel p;
    std::memset(&in, 0, sizeof in); std::memset(&ops, 0, sizeof ops);
    std::snprintf(in.name, sizeof in.name, "MarioParty4.rvz"); mp5_prep_fmt_name(MP5_DIMG_RVZ, MP5_DM_LZMA2, in.fmt_name, sizeof in.fmt_name);
    in.fmt = MP5_DIMG_RVZ; in.method = MP5_DM_LZMA2; in.slow = 1; in.disc_size = 1459978240ull; in.file_size = 900000000ull; in.free_bytes = 9000000000ull;
    static uint64_t s_done; static int s_end;
    ops.start = [](void*) { return 0; }; ops.request_cancel = [](void*) {}; ops.free_bytes = [](void*) -> uint64_t { return 9000000000ull; };
    ops.poll = [](void*, uint64_t* d, uint64_t* t, int* r, uint64_t* need) { *d = s_done; *t = 1459978240ull; *r = MP5_CONV_OK; *need = 0; return s_end; };
    ops.delete_original = [](void*) { return 0; }; ops.discard_partial = [](void*) { return 0; }; ops.save_notes = [](void*, const Mp5PrepNotes*) {}; ops.log = [](void*, const char*) {};
    const auto panel = [&](const char* name, double now, int buttons) {
        int hold = 0;
        mp5_prep_frame(&prep, now, buttons, &p, &hold); mp5_prep_frame(&prep, now + .1, 0, &p, &hold);
        BootUiModel q = model(2, 2.6); q.panel = &p; shot(name, q);
    };
    mp5_prep_decide(&in, 0, &dec); mp5_prep_init(&prep, &in, &dec, &ops, "GMPE01.iso");
    panel("31_prepare", 1., 0); panel("32_preparing", 3., 1); s_done = 600000000ull; panel("33_preparing_later", 200., 0); s_end = 1; panel("34_ready", 500., 0); panel("35_ready_delete", 502., 16);
    in.free_bytes = 300000000ull; s_end = 0; mp5_prep_decide(&in, 0, &dec); mp5_prep_init(&prep, &in, &dec, &ops, "GMPE01.iso"); panel("36_no_room", 1., 0);
    // rules of the pictures and the stamp
    using namespace mp5::titleart;
    Stamp s, r; s.picture = kPictureVersion; s.sum = 0xABCDEF01u; char text[96]; FormatStamp(s, text, sizeof text);
    CHECK(ParseStamp(text, r) && r.picture == s.picture && r.sum == s.sum, "stamp round trip");
    CHECK(!NeedsPictures(true, s, s.sum) && NeedsPictures(true, s, 1) && !NeedsPictures(false, Stamp{}, 0) && NeedsPictures(true, Stamp{}, 0), "when to write");
    char target[96]; Target(kIcon, "MP4V00001", target); CHECK(!std::strcmp(target, "ur0:appmeta/MP4V00001/icon0.png"), "%s", target);
    CHECK(ValidTitleId("MP4V00001") && !ValidTitleId("../../etc") && !ValidTitleId("MP4"), "title id");
    bootui_boot_done(); m = model(0, 2.2); m.progress = -1.f; bootui_compose(g_px.data(), &m);
    std::printf("%s look: %s\n", disc ? "disc" : "own", g_fail ? "FAILED" : "ok");
    return g_fail != 0;
}
