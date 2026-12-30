// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpcsnd.h -- the CPC's AY-3-8912 on the console's sound chip, two ways:
// as samples through its three tones used as a DAC (every note right, bass
// and drums and speech too), or as tones of its own, once a frame.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CPCSND_RING 1024                // samples waiting, at most (a power of 2)
#define CPCSND_BINS 2                   // runs of the AY's ticks a sample

void cpcsnd_init(uint32_t list_t, uint32_t per_list);   // the samples: per_list of them every list_t console cycles
void cpcsnd_reset(void);
void cpcsnd_run(void);                  // the sound up to now (cpc_now()), into the ring
void cpcsnd_due(void);                  // from cpc.c: the AY's queue is filling up
int cpcsnd_take(int16_t *s, int n);     // n samples for a list (fewer waiting: the last one again); returns how many there were
void cpcsnd_drop(void);                 // forget what's waiting (after a fast loading)
int cpcsnd_waiting(void);
void cpcsnd_frame(void);                // once a list: looks for samples
bool cpcsnd_busy(void);                 // the program is making samples through the volumes now
int cpcsnd_tones(uint8_t *psg);         // the AY as the console's own tones, for a frame: up to 16 bytes
