/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "port/test_env.h"
#include "mp5_msgfix.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* Two tables for Mario Party 4's English text (GMPE01).  kRules: short phrases, replaced wherever they stand (first match at a position wins:
 * specific before general).  ' ' in a find text matches one or more spaces / line breaks.  kWhole (below): whole messages rewritten by their
 * number, in our own words; the game's text is not copied here. */
static const struct { const char* find; const char* repl; } kRules[] = {
    { "the Rumble Feature", "Vibration" },
    { "The Rumble Feature", "Vibration" },
    { "Rumble Feature", "Vibration" },
    { "Rumble ON", "Vibration ON" },
    { "Rumble OFF", "Vibration OFF" },
    { "Control Stick", "Left Stick" },
};
#define NRULES ((int) (sizeof kRules / sizeof kRules[0]))

int mp5_msgfix_rule_count(void) { return NRULES; }

static int enc_char(char c)
{
    switch (c) {
        case ' ': return 16;
        case ',': return 130;
        case '.': return 133;
        case '!': return 194;
        case '?': return 195;
        case '\'': return 92;
        case '-': return 61;
        case '+': return 60;
        case ':': return 123;
        case '/': return 95;
        case '(': return 93;
        case ')': return 94;
        case '&': return 126;
        case '%': return 124;
        case '#': return 135;
        case '_': return 134;
        case '"': return 91;
    }
    return (unsigned char) c;
}

/* The text of a page or notice.  Other bytes would be the window's own codes (14, 15, 28, 30, 31, 255) or have no picture: never let through. */
int mp5_msg_encode(const char* s, unsigned char* out, int outmax)
{
    int n = 0;
    while (*s && n < outmax - 1) { unsigned char c = (unsigned char) *s++; out[n++] = (unsigned char) enc_char(c >= 0x20 && c <= 0x7E ? (char) c : '?'); }
    out[n] = 0;
    return n;
}

enum { P_LIT = 1, P_SPC, P_INS };
typedef struct { unsigned char kind, ch; } PItem;
typedef struct { PItem find[96]; int nf; unsigned char repl[96]; int nr; /* in repl, 0xFF = re-emit the captured insert */ } Rule;

static Rule s_rules[NRULES];
static int s_parsed;

static void parse_rules(void)
{
    int r;
    for (r = 0; r < NRULES; r++) {
        const char* f = kRules[r].find;
        const char* p = kRules[r].repl;
        Rule* R = &s_rules[r];
        R->nf = R->nr = 0;
        while (*f) {
            if (!strncmp(f, "{S}", 3)) { R->find[R->nf].kind = P_INS; R->nf++; f += 3; }
            else if (*f == ' ') { R->find[R->nf].kind = P_SPC; R->nf++; f++; }
            else { R->find[R->nf].kind = P_LIT; R->find[R->nf].ch = (unsigned char) enc_char(*f); R->nf++; f++; }
        }
        while (*p) {
            if (!strncmp(p, "{S}", 3)) { R->repl[R->nr++] = 0xFF; p += 3; }
            else R->repl[R->nr++] = (unsigned char) enc_char(*p++);
        }
    }
    s_parsed = 1;
}

static int is_code(unsigned char c) { return c == 14 || c == 28 || c == 30 || c == 31; }
static int is_letter(unsigned char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
static int lower(unsigned char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

/* Match rule at p (a token start).  Returns the end or NULL; *ins = captured insert code pointer. */
static const unsigned char* match(const Rule* R, const unsigned char* p, const unsigned char** ins)
{
    int i;
    *ins = NULL;
    for (i = 0; i < R->nf; i++) {
        const PItem* it = &R->find[i];
        if (!*p) return NULL;
        if (it->kind == P_LIT) {
            if (is_code(*p) || lower(*p) != lower(it->ch)) return NULL;
            if (i == 0 && *p != it->ch) return NULL;      /* the first letter is case sensitive: "The" and "the" are different rules */
            p++;
        } else if (it->kind == P_SPC) {
            if (*p != 16 && *p != 10) return NULL;
            while (*p == 16 || *p == 10) p++;
        } else {
            if (*p != 31) return NULL;
            *ins = p;
            p += 2;
        }
    }
    /* word boundaries: a rule that starts / ends with a letter must not cut a word */
    if (R->find[R->nf - 1].kind == P_LIT && is_letter(R->find[R->nf - 1].ch) && is_letter(*p)) return NULL;
    return p;
}

#define CACHE_N 4096
typedef struct { unsigned key; const unsigned char* src; unsigned char* out; int used; } Entry;
static Entry s_cache[CACHE_N];

void mp5_msgfix_reset(void)
{
    int i;
    for (i = 0; i < CACHE_N; i++) { free(s_cache[i].out); s_cache[i].out = NULL; s_cache[i].used = 0; }
}

/* ---- line re-flow: the game breaks lines by hand (code 10), so a longer replacement must not run out of its window ---- */
static int vis_width(const unsigned char* p, const unsigned char* e)    /* visible characters of p..e */
{
    int w = 0;
    while (p < e) {
        if (*p == 28 || *p == 30) p += 2;
        else if (*p == 14 || *p == 31) { w++; p += 2; }
        else { w++; p++; }
    }
    return w;
}

static int longest_line(const unsigned char* m)
{
    int best = 0;
    const unsigned char* ls = m;
    for (;; m++) {
        if (*m == 10 || *m == 255 || !*m) {
            int w = vis_width(ls, m);
            if (w > best) best = w;
            ls = m + 1;
            if (!*m) break;
        } else if (is_code(*m)) m++;
    }
    return best;
}

/* Rebuilds every page (text between 255 bytes) of out that has a line wider than the original message's widest line, breaking at spaces. */
static unsigned char* reflow(const unsigned char* orig, unsigned char* out)
{
    int W = longest_line(orig), orig_break = 0;
    { const unsigned char* t = orig; while (*t) { if (*t == 10) orig_break = 1; t += is_code(*t) ? 2 : 1; } }
    size_t n = 0, cap = 0;
    unsigned char *res, *q = out;
    while (out[cap]) cap++;
    res = (unsigned char*) malloc(cap * 2 + 64);
    if (!res) return out;
    for (;;) {
        unsigned char* pe = q;
        int too_long = 0, indent = 0, bad = 0;
        const unsigned char* ls = q;
        while (*pe && *pe != 255) {
            if (is_code(*pe)) { pe += 2; continue; }
            pe++;
        }
        /* inspect the page [q, pe) */
        {
            const unsigned char* t;
            for (t = q; t <= pe; ) {
                if (t == pe || *t == 10) {
                    if (vis_width(ls, t) > W) too_long = 1;
                    if (t != pe && (t[1] == 16 || t[1] == 32)) indent = 1;
                    ls = t + 1;
                    if (t == pe) break;
                    t++;
                } else t += is_code(*t) ? 2 : 1;
            }
            bad = indent || !orig_break;           /* indented choice lines or messages that never had a line break (titles) stay as they are */
        }
        if (too_long && !bad) {
            const unsigned char* w0 = q;
            int col = 0;
            while (w0 < pe) {
                const unsigned char* w1 = w0;
                int ww;
                while (w1 < pe && *w1 != 16 && *w1 != 10) w1 += is_code(*w1) ? 2 : 1;
                ww = vis_width(w0, w1);
                if (col > 0 && col + 1 + ww > W) { res[n++] = 10; col = 0; }
                else if (col > 0) { res[n++] = 16; col++; }
                memcpy(res + n, w0, (size_t) (w1 - w0));
                n += (size_t) (w1 - w0); col += ww;
                w0 = w1;
                while (w0 < pe && (*w0 == 16 || *w0 == 10)) w0++;
            }
        } else {
            memcpy(res + n, q, (size_t) (pe - q)); n += (size_t) (pe - q);
        }
        if (!*pe) break;
        res[n++] = *pe++;      /* the 255 */
        q = pe;
    }
    res[n] = 0;
    free(out);
    return res;
}

static unsigned char* rewrite(const unsigned char* msg)
{
    const unsigned char* p = msg;
    size_t cap = 0, n = 0;
    unsigned char* out;
    int changed = 0;
    while (msg[cap]) cap += is_code(msg[cap]) ? 2 : 1;
    cap = cap * 2 + 64;
    out = (unsigned char*) malloc(cap);
    if (!out) return NULL;
    while (*p) {
        int r, hit = 0;
        unsigned char c = *p;
        if (is_letter(c) && (p == msg || !is_letter(p[-1]) || (p >= msg + 2 && is_code(p[-2])))) {
            for (r = 0; r < NRULES && !hit; r++) {
                const unsigned char *ins, *end;
                if (s_rules[r].find[0].kind == P_LIT && s_rules[r].find[0].ch != c) continue;
                end = match(&s_rules[r], p, &ins);
                if (end) {
                    int k;
                    for (k = 0; k < s_rules[r].nr; k++) {
                        if (s_rules[r].repl[k] == 0xFF) { if (ins) { out[n++] = ins[0]; out[n++] = ins[1]; } }
                        else out[n++] = s_rules[r].repl[k];
                    }
                    p = end; hit = 1; changed = 1;
                }
            }
        }
        if (hit) continue;
        if (is_code(c)) { out[n++] = *p++; out[n++] = *p++; }
        else out[n++] = *p++;
        if (n + 80 > cap) { cap *= 2; out = (unsigned char*) realloc(out, cap); if (!out) return NULL; }
    }
    out[n] = 0;
    if (!changed) { free(out); return NULL; }
    return reflow(msg, out);
}

/* Whole messages, key = bank << 16 | number.  A message is replaced only when its own text holds `guard`, so another revision's or language's
 * numbering leaves the game's text alone.  Markup: \n line break, ^ page end (wait for a button), {Cn} colour, {In} button picture,
 * {Nn} inserted word, * a choice line; the game's page-start code is kept from the original message. */
#define KEY(b, m) (((unsigned) (b) << 16) | (unsigned) (m))
#define SLOT "{C2}Save {N1}{C8}"
#define FULL "There is not enough free\nspace to save your game.^Free some space on your\nstorage and try again.^"
static const struct { unsigned key; const char* guard; const char* text; } kWhole[] = {
    { KEY(16, 0), "Controller", "Player 1's controller is\nnot connected. Please\nconnect a controller." },
    { KEY(16, 1), "Memory", "Choose a save." },
    { KEY(16, 2), "Memory", "No save data storage is\navailable.^" },
    { KEY(16, 4), "Memory", "The data in " SLOT " is\ndamaged. Reset it now?\n     *Yes  *No" },
    { KEY(16, 5), "Memory", FULL },
    { KEY(16, 6), "Memory", FULL },
    { KEY(16, 10), "Slot", SLOT ": Copying..." },
    { KEY(16, 11), "Memory", "Please do not turn off\nthe system." },
    { KEY(16, 54), "Memory", "The save data could not\nbe reset.^" },
    { KEY(16, 55), "Slot", SLOT " cannot be used.^" },
    { KEY(16, 56), "Slot", SLOT ": Resetting..." },
    { KEY(16, 57), "Memory", "The data in " SLOT " does\nnot match this game.^" },
    { KEY(16, 59), "Slot", SLOT ": Deleting file..." },
    { KEY(16, 60), "Slot", SLOT ": Creating file..." },
    { KEY(16, 68), "Slot", SLOT ": Saving!" },
    { KEY(16, 69), "Memory", "The data in " SLOT " changed\nafter the game started.^" },
    { KEY(16, 71), "Memory", "No save data was found.^" },
    { KEY(16, 72), "Memory", "Please restore your save\ndata and press {I3}\nwhen ready." },
    { KEY(16, 74), "Memory", FULL },
    { KEY(16, 75), "Memory", "Continue without saving?\n   *Yes\n   *Try again" },
    { KEY(16, 76), "Memory", "Please free some storage\nspace and press {I3}\nwhen ready." },
    { KEY(16, 78), "format", "If you reset this data, all\nsaved files are lost. Proceed?\n     *Yes  *No" },
    { KEY(16, 79), "Memory", "Continue without saving?\n   *Yes\n   *Try again" },
    { KEY(16, 80), "Memory", "The save data is gone.^" },
    { KEY(16, 81), "Memory", "The data in " SLOT " does\nnot match this game.^" },
    { KEY(16, 83), "Memory", "The data in " SLOT " is\ndamaged and cannot be used.^" },
    { KEY(16, 40), "Rumble", "Vibration is set to\n{C5}ON{C8}." },
    { KEY(16, 41), "Rumble", "Vibration is set to\n{C5}OFF{C8}." },
    /* Options room: the first station (the GameCube's rumble machine) opens the port's Settings */
    { KEY(47, 1), "Rumble", "Settings: controls, picture,\nsound and more." },
    /* rumble minigames: without a motor (or with Vibration off) the game shows "!!" instead */
    { KEY(33, 111), "Rumble", "Without vibration, a \"!!\"\nappears when the wind picks up\nto tell you when to hold on." },
};
#define NWHOLE ((int) (sizeof kWhole / sizeof kWhole[0]))

int mp5_msgfix_whole_count(void) { return NWHOLE; }

static int has_word(const unsigned char* m, const char* w)
{
    size_t n = strlen(w), i;
    for (; *m; m++) {
        for (i = 0; i < n && m[i] == (unsigned char) enc_char(w[i]); i++) { }
        if (i == n) return 1;
        if (is_code(*m) && m[1]) m++;
    }
    return 0;
}

static unsigned char* whole(const unsigned char* msg, unsigned key)
{
    int i;
    for (i = 0; i < NWHOLE; i++) {
        const char* t;
        unsigned char* out;
        size_t n = 0;
        if (kWhole[i].key != key || !has_word(msg, kWhole[i].guard)) continue;
        out = (unsigned char*) malloc(strlen(kWhole[i].text) + 4);
        if (!out) return NULL;
        if (*msg == 11) out[n++] = 11;
        for (t = kWhole[i].text; *t; t++) {
            if (*t == '{' && (t[1] == 'C' || t[1] == 'I' || t[1] == 'N')) {
                char* end;
                out[n++] = t[1] == 'C' ? 30 : t[1] == 'I' ? 14 : 31;
                out[n++] = (unsigned char) strtol(t + 2, &end, 10);
                t = end;   /* the closing brace */
            } else if (*t == '\n') out[n++] = 10;
            else if (*t == '^') out[n++] = 255;
            else if (*t == '*') out[n++] = 15;
            else out[n++] = (unsigned char) enc_char(*t);
        }
        out[n] = 0;
        return out;
    }
    return NULL;
}

/* MP5_MSGFIX_LOG=1: prints "msgfix DDDD:NNNN" with the original and the rewritten text (before / after evidence on the host run) */
static void log_text(const char* tag, const unsigned char* m)
{
    fprintf(stderr, "  %s ", tag);
    for (; *m; m++) {
        if (is_code(*m)) { fprintf(stderr, "{%d:%d}", m[0], m[1]); m++; }
        else if (*m == 16) fputc(' ', stderr);
        else if (*m == 10) fputs("\\n", stderr);
        else if (*m == 133) fputc('.', stderr);
        else if (*m == 130) fputc(',', stderr);
        else if (*m == 92) fputc('\'', stderr);
        else if (*m == 194) fputc('!', stderr);
        else if (*m == 195) fputc('?', stderr);
        else if (*m == 255) fputs("<pg>", stderr);
        else if (*m >= 32 && *m < 127) fputc(*m, stderr);
        else fprintf(stderr, "<%d>", *m);
    }
    fputc('\n', stderr);
}

static unsigned char* fix(const unsigned char* msg, unsigned key)
{
    unsigned char* out;
    if (!*msg) return NULL;
    out = whole(msg, key);
    return out ? out : rewrite(msg);
}

const unsigned char* mp5_msgfix(const unsigned char* msg, unsigned key)
{
    Entry* e;
    unsigned h, tries;
    if (!msg) return NULL;
    if (MP5_TEST_ENV("MP5_NO_VITA_TEXT")) return NULL;      /* debug: the original GameCube wording */
    if (!s_parsed) parse_rules();
    h = (key * 2654435761u) >> 20;
    for (tries = 0; tries < CACHE_N; tries++, h++) {
        e = &s_cache[h % CACHE_N];
        if (!e->used) {
            e->used = 1; e->key = key; e->src = msg;
            e->out = fix(msg, key);
            if (e->out && MP5_TEST_ENV("MP5_MSGFIX_LOG")) {
                fprintf(stderr, "[msgfix] %04u:%04u\n", key >> 16, key & 0xFFFF);
                log_text("-", msg);
                log_text("+", e->out);
            }
            return e->out;
        }
        if (e->key == key && e->src == msg) return e->out;
    }
    return fix(msg, key);   /* table full: leaks one copy, cannot happen with < 4096 messages */
}
