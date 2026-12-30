/* SPDX-License-Identifier: GPL-3.0-or-later
   Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
   (Longshot Trinity v1.5.0) The game's HD rumble as sound for a DualSense's two voice coils.

   The game sends a value for each hand every 5 ms: a low and a high band, an amplitude and a frequency each. The motors got one strength each of that. A DualSense has a voice coil in
   each grip instead, and the console has a sound port for them (host/ps5/platform.c haptics_*): 48 kHz, the left channel the left grip. Here both bands of each hand are played as they
   are, each at the game's own frequency: the waves go on where they were as the values change (no clicks), an amplitude moves over the part of the grain its value has, and values that
   came since the last grain share it in their order, so a tap shorter than a grain is not lost. The amplitudes are twice the ones a Switch controller's HD rumble gets
   (host/hd_rumble.h hd_rumble_felt_amp, PAD_HAPTICS_STRONGER): the game asks for 0.02 to 0.2 for most effects.

   Pure, no console: tests/test_ps5_pad_haptics.py. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../hd_rumble.h"

enum { PAD_HAPTICS_RATE = 48000, PAD_HAPTICS_GRAIN = 256, PAD_HAPTICS_QUEUE = 8, PAD_HAPTICS_KEEP = 40 };   /* (KEEP: grains the last value is held with nothing new: ~0.2 s) */

typedef struct {
    float value[PAD_HAPTICS_QUEUE][4];   /* the values since the last grain, oldest first */
    int n, age;                          /* age: grains since the last one came */
    float last[4];                       /* the one in play */
    float phase[2], amp[2];              /* each band's wave, 0 to 1, and its amplitude now */
} PadHapticsSide;

/* A value of the game's for a hand (under the caller's lock, as pad_haptics_take) */
static inline void pad_haptics_push(PadHapticsSide *s, const float v[4]) {
    if (s->n == PAD_HAPTICS_QUEUE) memmove(s->value[0], s->value[1], sizeof s->value[0] * (PAD_HAPTICS_QUEUE - 1)), s->n--;   /* (the oldest goes) */
    memcpy(s->value[s->n++], v, sizeof s->value[0]);
}
/* The values for this grain, 1 to PAD_HAPTICS_QUEUE of them: the ones that came, else the last one held, else silence */
static inline int pad_haptics_take(PadHapticsSide *s, float out[PAD_HAPTICS_QUEUE][4]) {
    int n = s->n;
    if (n) {
        memcpy(out, s->value, sizeof s->value[0] * (size_t)n);
        memcpy(s->last, s->value[n - 1], sizeof s->last);
        s->n = s->age = 0;
        return n;
    }
    if (s->age < PAD_HAPTICS_KEEP) s->age++;
    else s->last[0] = s->last[2] = 0.0f;
    memcpy(out[0], s->last, sizeof s->last);
    return 1;
}
static inline float pad_haptics_hz(float hz, float otherwise) {   /* (a wave of 0 Hz would hold the coil off its middle) */
    if (!(hz > 0.0f)) return otherwise;
    return hz < 30.0f ? 30.0f : hz > 1000.0f ? 1000.0f : hz;
}
/* (v2.0.0) How much stronger than on a Switch controller, at the menu's 100%: a DualSense's coil moves a whole grip, and the game's usual 0.02 to 0.1, 0.14 to 0.27 on that curve, was hardly felt
   in play (December 28, 2026). A loud one stops at what the coil has */
#define PAD_HAPTICS_STRONGER 2.0f
/* One hand's grain into every second sample of out (its channel). gain: the menu's Vibration strength, 1 the game's. Answers whether anything moved */
static inline int pad_haptics_render(PadHapticsSide *s, float value[][4], int n, float gain, int frames, int16_t *out) {
    int moved = 0;
    gain *= PAD_HAPTICS_STRONGER;
    for (int k = 0, at = 0; k < n; k++) {
        const int end = frames * (k + 1) / n, count = end - at;
        float to[2] = {hd_rumble_felt_amp(value[k][0]) * gain, hd_rumble_felt_amp(value[k][2]) * gain};
        const float sum = to[0] + to[1];
        if (sum > 1.0f) to[0] /= sum, to[1] /= sum;   /* (past what the coil has: both bands less, their balance kept) */
        const float turn[2] = {pad_haptics_hz(value[k][1], 160.0f) / PAD_HAPTICS_RATE, pad_haptics_hz(value[k][3], 320.0f) / PAD_HAPTICS_RATE};
        if (to[0] <= 0.0f && to[1] <= 0.0f && s->amp[0] <= 0.0f && s->amp[1] <= 0.0f) {
            for (; at < end; at++) out[2 * at] = 0;
            continue;
        }
        moved = 1;
        const float step[2] = {(to[0] - s->amp[0]) / (float)count, (to[1] - s->amp[1]) / (float)count};
        for (; at < end; at++) {
            float x = 0.0f;
            for (int b = 0; b < 2; b++) {
                s->amp[b] += step[b];
                s->phase[b] += turn[b];
                if (s->phase[b] >= 1.0f) s->phase[b] -= 1.0f;
                x += s->amp[b] * sinf(6.2831853f * s->phase[b]);
            }
            x = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
            out[2 * at] = (int16_t)(x * 31000.0f);
        }
        s->amp[0] = to[0], s->amp[1] = to[1];
    }
    return moved;
}
