// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// fdctest.c -- the disk controller alone, with a disk made here: the ways
// of loading that some games have and AMSDOS doesn't. test/run.sh cpc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpc.h"
#include "fdc.h"

cpc_t cpc;                              // (only its clock is used)
static uint8_t img[0x100 + 4 * 0x1300];
static int bad;
static void check(bool ok, const char *what) { if (!ok) printf("  FAIL: %s\n", what), bad++; }
static void later(uint32_t us) { cpc.t += us; }

// track t: n sectors of 256 << (N - 1) bytes, IDs 0x11 on, each filled with its place
static void track(uint32_t at, int t, int n, int size) {
    uint8_t *h = img + at;
    memcpy(h, "Track-Info\r\n", 12);
    h[0x10] = (uint8_t)t; h[0x14] = (uint8_t)size; h[0x15] = (uint8_t)n; h[0x16] = 0x20;
    for (int i = 0; i < n; i++) {
        uint8_t *e = h + 0x18 + 8 * i;
        const int len = 128 << size;
        e[0] = (uint8_t)t; e[2] = (uint8_t)(0x11 + i); e[3] = (uint8_t)size; e[6] = (uint8_t)len; e[7] = (uint8_t)(len >> 8);
        memset(h + 0x100 + i * len, 0x40 + i, (size_t)len);
    }
}
static void command(const uint8_t *c, int n) { for (int i = 0; i < n; i++) later(20), fdc_data_w(c[i]); }
static int result(uint8_t *r) {         // the bytes it has to say
    int n = 0;
    for (int k = 0; k < 100 && n < 7; k++, later(10))
        if ((fdc_status() & 0xD0) == 0xD0) r[n++] = fdc_data_r();
        else if (n) break;
    return n;
}

int main(void) {
    memcpy(img, "EXTENDED CPC DSK File\r\n", 23);
    img[0x30] = 4; img[0x31] = 1;
    for (int t = 0; t < 4; t++) img[0x34 + t] = 0x13, track(0x100 + (uint32_t)t * 0x1300, t, 8, 2);
    track(0x100 + 3 * 0x1300, 3, 18, 1);                        // two turns of nine, ID for ID
    memcpy(img + 0x100 + 3 * 0x1300 + 0x18 + 72, img + 0x100 + 3 * 0x1300 + 0x18, 72);
    check(dsk_open(&fdc_disk[0], img, sizeof img), "the disk opens");
    check(dsk_sectors(&fdc_disk[0], 0, 0) == 8, "a usual track has its 8 sectors");
    check(dsk_sectors(&fdc_disk[0], 3, 0) == 18, "18 short sectors that fit a turn stay 18");
    for (int i = 0; i < 18; i++) img[0x100 + 3 * 0x1300 + 0x18 + 8 * i + 3] = 2;
    check(dsk_sectors(&fdc_disk[0], 3, 0) == 9, "a track held twice is one turn of 9");

    cpc.t = 1000000;
    fdc_reset();
    fdc_motor(true);
    later(1000000);
    uint8_t r[8];
    // a seek asked for again every 100 us still gets there
    int k = 0;
    for (; k < 5000; k++) {
        command((const uint8_t[]){0x0F, 0, 2}, 3);
        later(20);
        command((const uint8_t[]){0x08}, 1);
        if (result(r) == 2 && (r[0] & 0x20) && r[1] == 2) break;
    }
    check(k > 10 && k < 5000, "a seek asked for again and again gets there, and not at once");
    // Read Track: the sectors one after another from the index, whatever the ID asked for
    command((const uint8_t[]){0x42, 0, 2, 0, 0x18, 2, 8, 0x2A, 0xFF}, 9);
    int n = 0, wrong = 0;
    for (long us = 0; us < 1000000 && n < 8 * 512; us += 4, later(4)) {
        const uint8_t s = fdc_status();
        if ((s & 0xE0) == 0xE0) wrong += fdc_data_r() != 0x40 + n / 512, n++;
        else if ((s & 0xE0) == 0xC0) break;
    }
    check(n == 8 * 512 && !wrong, "Read Track gives all 8 sectors in the track's order");
    later(1000);
    check(result(r) == 7, "and then its result");
    if (!bad) printf("  fdc: all passed\n");
    return bad != 0;
}
