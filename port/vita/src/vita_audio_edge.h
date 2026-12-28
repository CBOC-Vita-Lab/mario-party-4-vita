/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The two edges of a gap in the sound (vita_audio_sink.c; test: port/vita/tests/audio_edge_test.c).
 * A grain is 256 frames and the ramp 384, so both ramps used to be cut off at the grain's end: the fade-in stopped at two thirds of the volume and the next
 * grain began at full volume, and after a gap it started from zero although the fade-out had not come down to zero.  Both are steps, heard as clicks
 * (Melee HD found the second one, 22 Dec).  Now the fade-in begins at the level the gap ended on and always reaches the sound inside its grain. */
#ifndef MP5_VITA_AUDIO_EDGE_H
#define MP5_VITA_AUDIO_EDGE_H
#include <stdint.h>

/* the sound is back: frames 0 .. f-1 of `out` go from (l, r) to what they hold */
static inline void audio_edge_in(int16_t* out, uint32_t f, int l, int r)
{
    uint32_t i;
    for (i = 0; i < f; ++i) {
        const int up = (int) (i + 1u), down = (int) (f - i), all = (int) (f + 1u);
        out[i * 2u] = (int16_t) (((int) out[i * 2u] * up + l * down) / all);
        out[i * 2u + 1u] = (int16_t) (((int) out[i * 2u + 1u] * up + r * down) / all);
    }
}
/* the sound stopped after (l, r): `frames` frames that go down towards zero; a gap that lasts longer goes on from the last one in the next grain */
static inline void audio_edge_out(int16_t* out, uint32_t frames, uint32_t fade, int l, int r)
{
    uint32_t i;
    for (i = 0; i < frames; ++i) {
        const int left = i < fade ? (int) (fade - i) : 0;
        out[i * 2u] = (int16_t) (l * left / (int) (fade + 1u));
        out[i * 2u + 1u] = (int16_t) (r * left / (int) (fade + 1u));
    }
}
#endif
