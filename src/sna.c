// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sna.c -- see sna.h.
#include "sna.h"

#include <string.h>

#include "cpc.h"
#include "cpcvid.h"

bool sna_ok(const uint8_t *d, uint32_t n, bool *m6128) {
    if (n < 0x100 || memcmp(d, "MV - SNA", 8)) return false;
    const uint32_t kb = d[0x6B] | (uint32_t)d[0x6C] << 8;
    if (kb != 64 && kb != 128) return false;
    if (n < 0x100 + kb * 1024) return false;
    *m6128 = kb == 128 || (d[0x10] >= 2 && d[0x6D] == 2);
    return true;
}

void sna_load(const uint8_t *d, uint32_t n) {
    const uint32_t kb = d[0x6B] | (uint32_t)d[0x6C] << 8;
    (void)n;
    cpcz80_t *z = &cpc.z;
#define W(at) (uint16_t)(d[at] | d[(at) + 1] << 8)
    z->af.w = W(0x11);
    z->bc.w = W(0x13);
    z->de.w = W(0x15);
    z->hl.w = W(0x17);
    z->r = d[0x19];
    z->r7 = d[0x19] & 0x80;
    z->i = d[0x1A];
    z->iff1 = d[0x1B] & 1;
    z->iff2 = d[0x1C] & 1;
    z->ix.w = W(0x1D);
    z->iy.w = W(0x1F);
    z->sp.w = W(0x21);
    z->pc.w = W(0x23);
    z->im = d[0x25] % 3;
    z->af2.w = W(0x26);
    z->bc2.w = W(0x28);
    z->de2.w = W(0x2A);
    z->hl2.w = W(0x2C);
    cpc.pen = d[0x2E] & 0x10 ? 16 : d[0x2E] & 15;
    for (int i = 0; i < 17; i++) {
        cpc.ink[i] = cpc_hw27[d[0x2F + i] & 31];
        cpcvid_ink(i);
    }
    cpc.rmr = d[0x40] & 0x1F;
    cpc.mode = cpc.rmr & 3;
    cpc.ram_cfg = d[0x41];
    cpc.cr_sel = d[0x42] & 31;
    for (int i = 0; i < 18; i++) cpc.cr[i] = d[0x43 + i];
    cpc.rom_sel = d[0x55];
    cpc.pa = d[0x56];
    cpc.pc = d[0x58];
    cpc.pctl = d[0x59];
    for (int i = 0; i < 16; i++) ay8910_write(&cpc.ay, cpc.t >> 3, i, d[0x5B + i]);
    cpc.ay.latch = d[0x5A] & 15;
    cpc.ay.active = 1;
    memcpy(cpc.ram, d + 0x100, kb * 1024);
    cpc.vcc = cpc.vlc = 0;
    cpc.vde = true;
    cpc.in_adj = false;
    cpc.ma_row = (uint16_t)(cpc.cr[12] << 8 | cpc.cr[13]);
    cpc_banks();
    cpc_events();
}
