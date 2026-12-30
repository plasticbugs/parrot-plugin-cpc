// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpcsnd.c -- see cpcsnd.h.
#include "cpcsnd.h"

#include <math.h>
#include <string.h>

#include "ay2sn/ay2sn.h"
#include "ay8910/aycart.h"
#include "cpc.h"

#define CONSOLE_HZ 3579545u
#define LEVELS     1700.0f              // the DAC's levels for the AY's three voices at full (tools/loudness.sh: as loud as a cartridge)
#define DIGI_WRITES 24                  // volume writes in a frame that mean samples

static aycart_t cart;
static int16_t ring[CPCSND_RING];
static uint32_t head, tail;             // made and taken, wrapping
static int bin_left;                    // ticks to go in the bin being made, and what it is so far
static int bin_n, bin_k;
static float bin_sum[3], samp;
static int16_t last;
static uint32_t vol_was, busy;            // (cpcsnd_frame's)

void cpcsnd_init(uint32_t list_t, uint32_t per_list) {
    aycart_init(&cart, 125000, list_t, per_list, CONSOLE_HZ, CPCSND_BINS, 15.0f, LEVELS);
    cpcsnd_reset();
}

void cpcsnd_reset(void) {
    head = tail = 0;
    bin_left = bin_n = bin_k = 0;
    samp = 0;
    last = 0;
    busy = 0;
}

CPC_HOT void cpcsnd_run(void) {
    const uint64_t to = cpc_now() >> 3;
    while (cpc.ay.tick < to) {
        if (!bin_left) {
            bin_n = bin_left = aycart_ticks(&cart);
            bin_sum[0] = bin_sum[1] = bin_sum[2] = 0;
        }
        const uint64_t have = to - cpc.ay.tick;
        const int n = have < (uint64_t)bin_left ? (int)have : bin_left;
        ay8910_run(&cpc.ay, n, bin_sum);
        bin_left -= n;
        if (bin_left) break;
        samp += (bin_sum[0] + bin_sum[1] + bin_sum[2]) / (float)(3 * bin_n);
        if (++bin_k < CPCSND_BINS) continue;
        const int16_t s = aycart_sample(&cart, samp / CPCSND_BINS);
        bin_k = 0;
        samp = 0;
        if (head - tail < CPCSND_RING) ring[head++ & (CPCSND_RING - 1)] = s;
    }
}

CPC_HOT void cpcsnd_due(void) { cpcsnd_run(); }

int cpcsnd_waiting(void) { return (int)(head - tail); }
void cpcsnd_drop(void) { tail = head; }

int cpcsnd_take(int16_t *s, int n) {
    int got = 0;
    for (int i = 0; i < n; i++) {
        if (tail != head) {
            last = ring[tail++ & (CPCSND_RING - 1)];
            got++;
        } else {
            last = (int16_t)(last - last / 32);     // (nothing: down to rest, no click)
        }
        s[i] = last;
    }
    return got;
}

// once a list: many volume writes since the last one mean samples
void cpcsnd_frame(void) {
    const uint32_t w = cpc.vol_writes - vol_was;
    vol_was = cpc.vol_writes;
    if (w >= DIGI_WRITES) busy = 30;
    else if (busy) busy--;
}
bool cpcsnd_busy(void) { return busy > 0; }

// ---- as the console's own tones --------------------------------------------------------------
// The AY's volumes (about 3 dB a step) on the console's 2 dB ones, 2 dB under the top: as loud as a cartridge
static const uint8_t ATT[16] = {15, 15, 15, 15, 15, 14, 13, 11, 10, 9, 8, 6, 5, 4, 2, 1};

int cpcsnd_tones(uint8_t *psg) {
    static uint32_t env_seen;
    static uint64_t env_at;
    static uint8_t noise_was = 0xFF;
    const uint8_t *r = cpc.ay.regs;
    const uint64_t now = cpc_now();
    if (cpc.env_writes != env_seen) {
        env_seen = cpc.env_writes;
        env_at = now;
    }
    const uint16_t ep = (uint16_t)(r[11] | r[12] << 8);
    // each channel's level, and its period as the console's
    int att[3], n[3];
    bool tone[3], noise[3];
    for (int k = 0; k < 3; k++) {
        int lv = r[8 + k] & 15;
        n[k] = (int)lroundf((float)(r[2 * k] | (r[2 * k + 1] & 15) << 8) * 1.789772f);
        tone[k] = !(r[7] >> k & 1);
        noise[k] = !(r[7] >> (3 + k) & 1);
        if (r[8 + k] & 16) {
            const uint8_t sh = r[13] & 15;
            const bool loops = (sh & 9) == 8;
            if (loops && ep && ep < 80) {               // a fast one: a wave of its own, or a rough average
                lv = 11;
                if (!tone[k] || n[k] < 8) {
                    tone[k] = true;
                    n[k] = (int)((float)ep * ((sh & 2) ? 32.0f : 16.0f) * 1.789772f);
                }
            } else {
                const uint64_t dt = now - env_at;
                lv = ay2sn_env_level(sh, ep, dt > 0x7FFFFFFF ? 0x7FFFFFFF : (uint32_t)dt);
            }
        }
        att[k] = ATT[lv];
        if (tone[k] && n[k] < 5) tone[k] = false;       // (too high to hear: a level, for samples)
        if (!tone[k] && !noise[k]) att[k] = 15;
    }
    // The console's lowest note is 109 Hz. One lower voice can be played by
    // its noise as a pulse, clocked by tone 3: 15 times lower.
    int bass = -1, natt = 15, on[3] = {0, 1, 2};
    for (int k = 0; k < 3; k++)
        if (noise[k] && att[k] < natt) natt = att[k];
    for (int k = 0; k < 3; k++)
        if (tone[k] && att[k] < 15 && n[k] > 1023 && (bass < 0 || att[k] < att[bass])) bass = k;
    if (bass >= 0 && natt <= att[bass]) bass = -1;      // a drum over it: the noise is that
    if (bass >= 0 && bass != 2) on[bass] = 2, on[2] = bass;     // which tone each voice has
    int m = 0;
    for (int k = 0; k < 3; k++) {
        const int t = on[k];
        int p = n[k], a = tone[k] ? att[k] : 15;
        if (k == bass) {
            p = (n[k] + 7) / 15;
            a = 15;
        } else if (p > 1023) {
            a = 15;                                     // (a second low voice: silent, not an octave up)
        }
        if (a < 15 || k == bass) {
            psg[m++] = (uint8_t)(0x80 | t << 5 | (p & 15));
            psg[m++] = (uint8_t)(p >> 4 & 63);
        }
        psg[m++] = (uint8_t)(0x90 | t << 5 | a);
    }
    uint8_t reg = noise_was;
    int na = 15;
    if (bass >= 0) {
        reg = 3;
        na = att[bass] > 3 ? att[bass] - 4 : 0;         // (a thin pulse: a little louder)
    } else if (natt < 15) {
        const int np = r[6] & 31;
        reg = np < 11 ? 4 : np < 22 ? 5 : 6;            // (the console's three rates: 7, 3.5 and 1.7 kHz)
        na = natt;
    }
    if (reg != noise_was && reg != 0xFF) psg[m++] = (uint8_t)(0xE0 | reg);
    noise_was = reg;
    psg[m++] = (uint8_t)(0xF0 | na);
    return m;
}
