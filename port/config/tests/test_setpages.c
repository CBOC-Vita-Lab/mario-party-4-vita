/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Every text the Settings pages can show (every page and row, the save question, the button editor) is built by settings_page.c
 * and walked with the game's parser: each must come out whole, inside the window, with no wait for a key. */
#include <stdio.h>
#include "../../vita/src/ui/settings_page.c"

int test_window_walk(const unsigned char *mess, int w, int h);

static int s_bad, s_n;

static int glyphs(const u8 *b)
{
    int n = 0;
    while (*b) {
        if (*b == 14 || *b == 30) { b += 2; continue; }
        if (*b >= 48) n++;
        b++;
    }
    return n;
}

static void check(const char *what)
{
    static Msg m;
    int got, want;
    build(&m);
    want = 2 * glyphs(m.b); /* every glyph and its shadow */
    got = test_window_walk(m.b, 544, 368);
    s_n++;
    if (got != want || !want || m.n >= BUF_MAX - 4) {
        s_bad++;
        printf("FAIL %s (page %d row %d): %d of %d glyphs, %d bytes\n", what, s_page, s_sel, got, want, m.n);
    }
}

int main(void)
{
    int ids[MP5S_ROWS_MAX + 1], n, i, v;
    for (s_page = 0; s_page < MP5S_TABS; s_page++) {
        n = page_rows(s_page, ids);
        for (s_sel = 0; s_sel < n; s_sel++) {
            if (ids[s_sel] < 0 || s_page == MP5S_INFO_PAGE) { check("page"); continue; }
            v = mp5s_get(ids[s_sel]);
            for (i = 0; i < (mp5s_info(ids[s_sel])->is_scale ? 10 : mp5s_info(ids[s_sel])->nchoice); i++) {
                mp5s_set(ids[s_sel], mp5s_info(ids[s_sel])->is_scale ? i + 1 : i);
                check("value");
            }
            mp5s_set(ids[s_sel], v);
        }
    }
    mp5s_set_disc("Mario Party 4 (USA) (Rev 1).rvz", "RVZ", 1); /* About with its longest form: the convert row */
    s_page = MP5S_INFO_PAGE;
    for (s_sel = 0; s_sel < 2; s_sel++) check("about, slow disc");
    s_page = 0;
    s_sel = 0;
    s_prompt = 1;
    for (s_psel = 0; s_psel < 3; s_psel++) check("save question");
    s_save_failed = 1;
    s_psel = 0;
    check("save failed");
    s_prompt = 0;
    s_custom = 1;
    for (s_csel = 0; s_csel < MP5_CUSTOM_BIND_COUNT; s_csel++) check("buttons");
    printf("settings pages: %d texts, %d failed\n", s_n, s_bad);
    return s_bad != 0;
}
