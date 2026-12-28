/* The edges of a gap in the sound (vita_audio_edge.h): plays the audio thread's own sequence on grains of 256 frames, with gaps of every kind, and
 * looks for the largest step between two neighbouring samples.  OLD=1 on the command line of the compiler builds the code before 23 Dec: it must fail. */
#include "../src/vita_audio_edge.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#define GRAIN 256u
#define FADE 384u
int main(void)
{
    static int16_t out[GRAIN * 2u];
    unsigned round, seed = 1, worst = 0, worst_kind = 0;
    for (round = 0; round < 20000; ++round) {
        /* a loud slow tone (at most 330 a sample by itself); grains arrive full, cut short or not at all */
        static double ph; static int ll, lr, fade_in, have; int prev_l = ll, prev_r = lr; uint32_t n, i;
        seed = seed * 1103515245u + 12345u;
        n = (seed >> 16) % 4u ? GRAIN : (seed >> 20) % 2u ? 0u : (seed >> 8) % GRAIN;
        for (i = 0; i < n; ++i) { ph += 0.011; out[i * 2] = (int16_t) (30000 * sin(ph)); out[i * 2 + 1] = (int16_t) (30000 * cos(ph)); }
        if (n != 0 && fade_in) {
#ifdef OLD
            for (i = 0; i < (n < FADE ? n : FADE); ++i) { out[i * 2] = out[i * 2] * (int) (i + 1) / (int) (FADE + 1); out[i * 2 + 1] = out[i * 2 + 1] * (int) (i + 1) / (int) (FADE + 1); }
#else
            audio_edge_in(out, n < FADE ? n : FADE, ll, lr);
#endif
            fade_in = 0;
        }
        if (n < GRAIN) { audio_edge_out(out + n * 2, GRAIN - n, FADE, n ? out[(n - 1) * 2] : ll, n ? out[(n - 1) * 2 + 1] : lr); fade_in = 1; }
        for (i = 0; i < GRAIN; ++i) {
            const unsigned d = (unsigned) (abs(out[i * 2] - prev_l) > abs(out[i * 2 + 1] - prev_r) ? abs(out[i * 2] - prev_l) : abs(out[i * 2 + 1] - prev_r));
            /* (a grain that arrives with fewer than 64 frames has no room for a soft ramp: not counted) */
            if (have && d > worst && !(n && n < 64u)) { worst = d; worst_kind = n; }
            prev_l = out[i * 2]; prev_r = out[i * 2 + 1];
        }
        ll = prev_l; lr = prev_r; have = 1;
    }
    printf("largest step between two samples %u (grain with %u frames of sound)\n", worst, worst_kind);
    if (worst > 1400u) { puts("FAIL: a click"); return 1; }
    puts("PASS: no step at the edges of a gap");
    return 0;
}
