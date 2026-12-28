/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Runs every message of the disc's English message file through mp5_msgfix and fails when GameCube wording is left.
 *   test_msgfix <mess/board_e.dat> [-v]     (-v prints every change: the game's text, keep it out of the repo) */
#include "mp5_msgfix.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static uint32_t be32(const unsigned char* p) { return (uint32_t) p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t be16(const unsigned char* p) { return p[0] << 8 | p[1]; }
static void text(const unsigned char* m, char* out, size_t cap)
{
    size_t n = 0;
    for (; *m && n + 8 < cap; m++) {
        unsigned c = *m;
        if (c == 14 || c == 28 || c == 30 || c == 31) { m++; if (c == 14 || c == 31) out[n++] = '@'; continue; }
        if (c == 16 || c == 10) c = ' '; else if (c == 130) c = ','; else if (c == 133) c = '.'; else if (c == 194) c = '!';
        else if (c == 195) c = '?'; else if (c == 92) c = '\''; else if (c < 32 || c > 126) continue;
        if (c == ' ' && n && out[n - 1] == ' ') continue;
        out[n++] = (char) c;
    }
    out[n] = 0;
}
int main(int argc, char** argv)
{
    static const char* const bad[] = { "Memory Card", "GameCube", "Socket", "POWER", "Rumble Feature", "Control Stick", "Slot @", "Slot A", "Slot B", "Format" };
    FILE* f;
    unsigned char* d;
    long size;
    uint32_t banks, table, b, m;
    int changed = 0, total = 0, left = 0;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) { fprintf(stderr, "usage: test_msgfix mess/board_e.dat [-v]\n"); return 1; }
    fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET);
    d = malloc(size);
    if (fread(d, 1, size, f) != (size_t) size) return 1;
    banks = be32(d); table = be32(d + 4);
    for (b = 0; b < banks; b++) {
        uint32_t bank = be16(d + table + 4 * b), ofs = be32(d + 4 + 4 * be16(d + table + 4 * b + 2)), count;
        if (ofs + 4 > (uint32_t) size) continue;   /* the table's count is one more than its banks */
        count = be32(d + ofs);
        for (m = 0; m < count; m++) {
            const unsigned char* msg = d + ofs + be32(d + ofs + 4 + 4 * m);
            const unsigned char* r = mp5_msgfix(msg, bank << 16 | m);
            static char was[8192], now[8192];
            size_t k;
            total++;
            text(r ? r : msg, now, sizeof now);
            if (r) {
                changed++;
                if (argc > 2) { text(msg, was, sizeof was); printf("%u:%u\n  - %s\n  + %s\n", bank, m, was, now); }
            }
            for (k = 0; k < sizeof bad / sizeof bad[0]; k++)
                if (strstr(now, bad[k])) { printf("LEFT %u:%u has \"%s\"\n", bank, m, bad[k]); left++; break; }
        }
    }
    fprintf(stderr, "msgfix: %d of %d messages changed (%d phrase rules, %d whole messages), %d with GameCube wording left\n", changed, total,
        mp5_msgfix_rule_count(), mp5_msgfix_whole_count(), left);
    return left != 0 || changed == 0;
}
