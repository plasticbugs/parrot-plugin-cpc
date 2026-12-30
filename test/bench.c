// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// bench.c -- the plugin's work for a list, for tools/armcount: the CPC for a
// list's time, the picture, the sound and the list. test/bench.sh builds it.
//
//   armcount.py BENCH.elf --load os_rom=OS16K --load 0x11300000=BASIC16K
//       --load 0x11304000=AMSDOS --load 0x11000000=GAME.dsk --load script=TEXT
//
// The script is lines: "size N" (the disk's), "464", "tones" (the console's
// chip), "type TEXT" and "key K FROM TO" (a key's number, in CPC frames),
// "from N" (counts the pictures made and shown from that list on).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arcade/arcdac.h"
#include "arcade/arclist.h"
#include "benchclock.h"
#include "cpc.h"
#include "cpcsnd.h"
#include "cpcvid.h"
#include "cvframes.h"
#include "cvpsram.h"
#include "fdc.h"
#include "dsk.h"
#include "nescv/nescv.h"
#include "typist.h"

uint8_t os_rom[0x4000];
char script[1024];
static uint8_t ram[0x20000];
static nescv_t enc;
static arc_dac_t dac;
static uint8_t list[CVF_LIST_MAX];
uint32_t pictures, frames, list_bytes, from, made, shown;
static struct { int key; uint32_t from, to; } keys[24];
static int nkeys;
static bool tones;

static CPC_HOT void on_band(int r, const uint8_t *px) { nescv_band(&enc, r, px, 256, NULL); }
static CPC_HOT void on_done(uint8_t border) {
    nescv_band_done(&enc, ++pictures, border);
}

static void frame_step(void) {
    if (cpc.frames == frames) return;
    frames = cpc.frames;
    typist_frame();
    if (typist_busy()) return;
    cpc_keys_up();
    for (int i = 0; i < nkeys; i++)
        if (frames >= keys[i].from && frames < keys[i].to) cpc_key(keys[i].key, true);
}

static void bench_list(void) {
    static uint64_t t;
    static uint32_t n, p0, f0;
    if (n++ == from) p0 = pictures, f0 = enc.stats.flips + enc.stats.same;
    made = pictures - p0;               // since the list the script's "from N" names
    shown = enc.stats.flips + enc.stats.same - f0;
    static int32_t behind;              // (as main.c's)
    const uint32_t t0 = bench_us();
    cpcvid.want = behind == 0 && nescv_wants_picture(&enc);
    t += (uint64_t)(tones ? ARC_FRAME_T : ARC_PCM_PERIOD_T) * 1000000u * 65536u / ARC_CONSOLE_HZ;
    cpc_run_to(t >> 16);
    frame_step();
    cpcsnd_run();
    cpcsnd_frame();
    if (tones) {
        uint8_t psg[24];
        const int n = cpcsnd_tones(psg);
        cpcsnd_drop();
        list_bytes += nescv_tv_frame(&enc, psg, n, list);
    } else {
        int16_t s[ARC_PCM_N];
        cpcsnd_take(s, ARC_PCM_N);
        list_bytes += nescv_pcm_list(&enc, arc_dac_samples(&dac, s, ARC_PCM_N), list);
    }
    behind += (int32_t)(bench_us() - t0) - 15900;
    if (behind < 0) behind = 0;
    if (behind > 60000) behind = 60000;
}

void __attribute__((noinline)) bench_mark(void) { __asm volatile("" ::: "memory"); }

int main(void) {
    nescv_init(&enc);
    arc_dac_init(&dac);
    cpcvid_init();
    cpcvid.band = on_band;
    cpcvid.done = on_done;
    bool m6128 = true;
    uint32_t size = 0;
    const char *type = NULL;
    for (char *p = script; *p;) {
        char *e = strchr(p, '\n');
        if (e) *e = 0;
        if (!strncmp(p, "size ", 5)) size = (uint32_t)atoi(p + 5);
        else if (!strncmp(p, "from ", 5)) from = (uint32_t)atoi(p + 5);
        else if (!strcmp(p, "464")) m6128 = false;
        else if (!strcmp(p, "tones")) tones = true;
        else if (!strncmp(p, "type ", 5)) type = p + 5;
        else if (!strncmp(p, "key ", 4) && nkeys < 24) {
            char *q;
            keys[nkeys].key = (int)strtol(p + 4, &q, 10);
            keys[nkeys].from = (uint32_t)strtol(q, &q, 10);
            keys[nkeys++].to = (uint32_t)strtol(q, &q, 10);
        }
        if (!e) break;
        p = e + 1;
    }
    cpc_init(m6128, ram, os_rom, (const uint8_t *)CVPSRAM_CACHED + 0x300000, (const uint8_t *)CVPSRAM_CACHED + 0x304000);
    cpcsnd_init(ARC_PCM_PERIOD_T, ARC_PCM_N);
    if (size) dsk_open(&fdc_disk[0], (uint8_t *)CVPSRAM_CACHED, size);
    if (type) { for (char *q = (char *)type; *q; q++) if (*q == '\r') *q = '\n'; typist_start(type, 60); };
    for (;;) {
        bench_list();
        bench_mark();
    }
}

extern uint32_t __stack_top;
void __attribute__((naked, noreturn)) _start(void) { __asm volatile("ldr sp, =__stack_top\n bl main\n b ."); }
void *_sbrk(int n) { (void)n; return (void *)-1; }
