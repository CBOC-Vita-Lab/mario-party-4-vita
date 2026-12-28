/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The start-up Settings (SELECT + START while the game starts).  Drawn with the pieces of boot.c: the game's own window, font, star and hand, or ours
 * before a disc has been seen (docs/LOOK.md). */
#include "settings_screen.h"
#include "mp5_settings.h"
#include "pad_map_core.h"
#include "boot.h"
#include "ui_strings.h"
#include <stdio.h>
#include <string.h>
#ifdef __vita__
#include <psp2/apputil.h>
#include <psp2/system_param.h>
extern void mp5_titleart_load_win(void) __attribute__((weak));   /* boot_titleart.cpp */
#endif

static int circle_enter(void)
{
#ifdef __vita__
    static int s_cached = -1;
    if (s_cached < 0) {
        int v = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
        if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &v) < 0) {
            SceAppUtilInitParam init = { 0 };
            SceAppUtilBootParam boot = { 0 };
            (void) sceAppUtilInit(&init, &boot);
            if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &v) < 0)
                v = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
        }
        s_cached = (v == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE) ? 1 : 0;
    }
    return s_cached;
#else
    return 0;
#endif
}

void mp5_ss_init(Mp5SettingsScreen* s)
{
    memset(s, 0, sizeof *s);
    bootui_set_circle_enter(circle_enter());
#ifdef __vita__
    if (mp5_titleart_load_win) mp5_titleart_load_win();
#endif
}

enum { PR_SAVE_RESTART, PR_SAVE_LATER, PR_SAVE, PR_DISCARD, PR_STAY };
static int prompt_opts(int* k)
{
    int n = 0;
    if (mp5s_needs_restart()) { k[n++] = PR_SAVE_RESTART; k[n++] = PR_SAVE_LATER; }
    else k[n++] = PR_SAVE;
    k[n++] = PR_DISCARD; k[n++] = PR_STAY;
    return n;
}
static const char* prompt_label(int k)
{
    static const char* const t[] = { "Save and Start Again", "Save, Restart Later", "Save", "Discard Changes", "Keep Editing" };
    return t[k];
}

static int rows_of(int page, int* ids)
{
    int n;
    if (page == MP5S_INFO_PAGE) { ids[0] = -2; return 1; }   /* About: lines, one dummy entry */
    n = mp5s_page_rows(page, ids);
    if (page == MP5S_PAGES - 1) ids[n++] = -1;   /* Reset to Defaults (last page with rows) */
    return n;
}

#define X0 118.f            /* left edge of the words */
#define X1 842.f            /* right edge */
#define VAL_X 520.f

/* words that wrap at `w`; returns the lines used */
static int wrapped(uint32_t* px, float x, float y, float w, const char* s, int style, int max_lines)
{
    char line[256] = "", next[256];
    int lines = 0;
    while (*s && lines < max_lines) {
        const char* e = s;
        size_t n;
        while (*e && *e != ' ') ++e;
        n = (size_t) (e - s);
        if (n > 60) n = 60;
        snprintf(next, sizeof next, "%.180s%s%.*s", line, line[0] ? " " : "", (int) n, s);
        if (line[0] && bootui_ui_text_w(next, style) > w) {
            bootui_ui_text(px, x, y + 30.f * (float) lines++, line, style, 1.f);
            line[0] = 0;
            continue;
        }
        memcpy(line, next, sizeof line);
        for (s += n; *s == ' '; ++s) { }
    }
    if (line[0] && lines < max_lines) bootui_ui_text(px, x, y + 30.f * (float) lines++, line, style, 1.f);
    return lines;
}
static float legend(uint32_t* px, float x, float y, int which, const char* t)
{
    bootui_ui_button(px, x + 14.f, y + 15.f, which);
    bootui_ui_text(px, x + 36.f, y, t, 0, 1.f);
    return x + 70.f + bootui_ui_text_w(t, 0);
}

static void draw_base(uint32_t* px, const Mp5SettingsScreen* s)
{
    int ids[MP5S_ROWS_MAX + 1], n = rows_of(s->page, ids), i;
    const int about = s->page == MP5S_INFO_PAGE;
    const float open = bootui_ui_open(1);
    char buf[120];
    bootui_ui_begin(px);
    bootui_ui_window(px, 208.f, 800.f, 372.f, open);
    bootui_ui_window(px, 470.f, 800.f, 126.f, open);
    if (open < .999f || open > 1.001f) return;
    bootui_ui_text(px, X0, 36.f, mp5s_page_title(s->page), 1, 1.f);
    snprintf(buf, sizeof buf, "~L~  %d / %d  ~R~", s->page + 1, MP5S_TABS);
    bootui_ui_text(px, X1 - bootui_ui_text_w(buf, 0), 36.f, buf, 0, 1.f);
    if (about) {
        for (i = 0; i < 9 && mp5s_about_line(i, buf, sizeof buf); i++) {
            const char* t = buf;
            const int note = *t == '-';
            if (*t == '!' || *t == '-') t++;
            bootui_ui_text(px, X0, 88.f + (float) i * 32.f, t, note ? 2 : 0, 1.f);
        }
        legend(px, X0, 457.f, 1, "Back");
        return;
    }
    for (i = 0; i < n; i++) {
        const float y = 92.f + (float) i * 48.f;
        const int sel = i == s->sel;
        if (sel) bootui_ui_hand(px, X0 + 42.f, y + 16.f);
        if (ids[i] < 0) { bootui_ui_text(px, X0 + 42.f, y, mp5_str(MP5_STR_SET_RESET_ROW), 0, 1.f); continue; }
        {
            const mp5s_desc* d = mp5s_info(ids[i]);
            const int v = mp5s_get(ids[i]);
            bootui_ui_text(px, X0 + 42.f, y, d->name, 0, 1.f);
            if (d->is_scale) {
                int k;
                for (k = 0; k < 10; k++) bootui_ui_star(px, VAL_X + 14.f + (float) k * 30.f, y + 15.f, .76f, k < v);
            } else {
                char val[80];
                mp5s_value_text(ids[i], val, sizeof val);
                snprintf(buf, sizeof buf, mp5s_is_default(ids[i]) ? "%s" : "~%s~", val);   /* blue: the player changed it */
                bootui_ui_text(px, VAL_X, y, buf, 0, 1.f);
            }
        }
    }
    {
        const char* help = ids[s->sel] < 0 ? mp5_str(MP5_STR_SET_RESET_HELP) : mp5s_info(ids[s->sel])->help;
        float x = X0;
        wrapped(px, X0, 422.f, X1 - X0, help, 0, 2);
        x = legend(px, x, 487.f, 0, "Change"); x = legend(px, x, 487.f, 1, "Back"); legend(px, x, 487.f, 2, "Default");
        if (ids[s->sel] >= 0 && mp5s_info(ids[s->sel])->next_start) {
            const char* t = "From the next start";
            bootui_ui_text(px, X1 - bootui_ui_text_w(t, 2), 487.f, t, 2, 1.f);
        }
    }
}

static void draw_prompt(uint32_t* px, const Mp5SettingsScreen* s)
{
    int k[4], n = prompt_opts(k), i;
    const float open = bootui_ui_open(2), h = 172.f + 36.f * (float) n + (s->save_failed ? 30.f : 0.f), x = 300.f;
    float y = 272.f - h * .5f + 20.f;
    bootui_ui_begin(px);
    bootui_ui_window(px, 272.f, 470.f, h, open);
    if (open < .999f || open > 1.001f) return;
    bootui_ui_text(px, x, y, mp5_str(MP5_STR_SET_SAVE_Q), 1, 1.f); y += 40.f;
    bootui_ui_text(px, x, y, mp5s_needs_restart() ? "Some need a new start." : "They are not saved yet.", 0, 1.f); y += 44.f;
    for (i = 0; i < n; i++, y += 36.f) {
        if (i == s->psel) bootui_ui_hand(px, x + 44.f, y + 16.f);
        bootui_ui_text(px, x + 44.f, y, prompt_label(k[i]), 0, 1.f);
    }
    if (s->save_failed) { bootui_ui_text(px, x, y, mp5_str(MP5_STR_SET_SAVE_FAILED), 2, 1.f); y += 30.f; }
    y += 10.f;
    legend(px, legend(px, x, y, 0, "Choose"), y, 1, "Back");
}

void mp5_ss_draw(uint32_t* px, const Mp5SettingsScreen* s)
{
    if (s->prompt) draw_prompt(px, s);
    else draw_base(px, s);
}

static void bump(int id, int dir)
{
    const mp5s_desc* d = mp5s_info(id);
    int v = mp5s_get(id), nv = v + dir;
    if (d->is_scale) nv = nv < 1 ? 1 : nv > 10 ? 10 : nv;
    else nv = nv < 0 ? 0 : nv >= d->nchoice ? d->nchoice - 1 : nv;
    mp5s_set(id, nv);
}

/* Leaving: nothing changed = leave; else open the box. */
static int try_leave(Mp5SettingsScreen* s)
{
    if (!mp5s_dirty()) return 1;
    s->prompt = 1; s->psel = 0; s->save_failed = 0;
    return 0;
}

static int prompt_input(Mp5SettingsScreen* s, uint32_t down)
{
    const uint32_t ok_btn = circle_enter() ? MPB_CIRCLE : MPB_CROSS;
    const uint32_t back_btn = circle_enter() ? MPB_CROSS : MPB_CIRCLE;
    int k[4], n = prompt_opts(k);
    if (down & MPB_UP) s->psel = (s->psel + n - 1) % n;
    if (down & MPB_DOWN) s->psel = (s->psel + 1) % n;
    if (down & back_btn) { s->prompt = 0; return 0; }   /* back = stay */
    if (down & (ok_btn | MPB_START)) {
        switch (k[s->psel]) {
            case PR_STAY: s->prompt = 0; return 0;
            case PR_DISCARD: mp5s_discard(); s->prompt = 0; return 1;
            default:
                if (!mp5s_save()) { s->save_failed = 1; return 0; }
                s->saved_flash = 1;
                if (k[s->psel] == PR_SAVE_RESTART) s->restart_now = 1;
                s->prompt = 0;
                return 1;
        }
    }
    return 0;
}

int mp5_ss_input(Mp5SettingsScreen* s, uint32_t down)
{
    const uint32_t ok_btn = circle_enter() ? MPB_CIRCLE : MPB_CROSS;
    const uint32_t back_btn = circle_enter() ? MPB_CROSS : MPB_CIRCLE;
    if (s->prompt) return prompt_input(s, down);
    int ids[MP5S_ROWS_MAX + 1], n = rows_of(s->page, ids);
    if (s->page == MP5S_INFO_PAGE) {   /* About */
        if (down & MPB_L2) s->page = (s->page + MP5S_TABS - 1) % MP5S_TABS;
        if (down & MPB_R2) s->page = (s->page + 1) % MP5S_TABS;
        if (down & MPB_L1) s->page = (s->page + MP5S_TABS - 1) % MP5S_TABS;
        if (down & MPB_R1) s->page = (s->page + 1) % MP5S_TABS;
        s->sel = 0;
        if (down & (back_btn | MPB_START)) return try_leave(s);
        return 0;
    }
    if (down & MPB_UP) s->sel = (s->sel + n - 1) % n;
    if (down & MPB_DOWN) s->sel = (s->sel + 1) % n;
    if (down & MPB_LEFT) { if (ids[s->sel] >= 0) bump(ids[s->sel], -1); }
    if (down & MPB_RIGHT) { if (ids[s->sel] >= 0) bump(ids[s->sel], +1); }
    if (down & ok_btn) {
        if (ids[s->sel] == -1) mp5s_reset();
        else {
            const mp5s_desc* d = mp5s_info(ids[s->sel]);
            int v = mp5s_get(ids[s->sel]);
            if (d->is_scale) bump(ids[s->sel], v >= 10 ? -9 : 1);
            else bump(ids[s->sel], v + 1 >= d->nchoice ? -v : 1);
        }
    }
    if ((down & MPB_TRIANGLE) && ids[s->sel] >= 0) mp5s_set(ids[s->sel], mp5s_info(ids[s->sel])->def);
    if (down & MPB_L2) { s->page = (s->page + MP5S_TABS - 1) % MP5S_TABS; s->sel = 0; }   /* MPB_L2 / MPB_R2 are the handheld shoulders (pad_map_core.h) */
    if (down & MPB_R2) { s->page = (s->page + 1) % MP5S_TABS; s->sel = 0; }
    if (down & (MPB_L1 | MPB_R1)) { if (down & MPB_L1) s->page = (s->page + MP5S_TABS - 1) % MP5S_TABS; else s->page = (s->page + 1) % MP5S_TABS; s->sel = 0; }
    n = rows_of(s->page, ids);
    if (s->sel >= n) s->sel = n - 1;
    if (down & (back_btn | MPB_START)) return try_leave(s);
    return 0;
}
