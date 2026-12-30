// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpc.c -- see cpc.h.
#include "cpc.h"

#include <string.h>

#include "cpcsnd.h"
#include "cpcvid.h"
#include "fdc.h"

cpc_t cpc;
#ifdef CPC_HOST_PICTURE
void (*cpc_host_out)(uint16_t port, uint8_t v);
#endif

const uint8_t cpc_hw27[32] = {13, 13, 19, 25, 1, 7, 10, 16, 7, 25, 24, 26, 6, 8, 15, 17,
                              1, 19, 18, 20, 0, 2, 9, 11, 4, 22, 21, 23, 3, 5, 12, 14};

// what the CRTC keeps of each register, and what it gives back (a type 0)
static const uint8_t CR_MASK[18] = {0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xF3,
                                    0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF};

// ---- memory ------------------------------------------------------------------------------
CPC_HOT void cpc_banks(void) {
    // the 6128's eight layouts of its 128K
    static const uint8_t MAP[8][4] = {{0, 1, 2, 3}, {0, 1, 2, 7}, {4, 5, 6, 7}, {0, 3, 2, 7},
                                      {0, 4, 2, 3}, {0, 5, 2, 3}, {0, 6, 2, 3}, {0, 7, 2, 3}};
    const uint8_t *m = MAP[cpc.m6128 ? cpc.ram_cfg & 7 : 0];
    for (int i = 0; i < 4; i++) cpc.z.rb[i] = cpc.z.wb[i] = cpc.ram + m[i] * 0x4000;
    if (!(cpc.rmr & 4)) cpc.z.rb[0] = cpc.os;
    if (!(cpc.rmr & 8)) cpc.z.rb[3] = cpc.rom_sel == 7 && cpc.amsdos ? cpc.amsdos : cpc.basic;
}

// ---- the AY and the keyboard, behind the 8255 ----------------------------------------------
static uint8_t ay_port_r(void *user, int port) {
    (void)user;
    const int row = cpc.pc & 15;
    return port == 0 && row < 10 ? cpc.keys[row] : 0xFF;
}

static CPC_HOT void ay_bus(void) {
    switch (cpc.pc >> 6) {
    case 3: ay8910_address_w(&cpc.ay, cpc.pa); break;
    case 2:
        if (cpc.ay.active) {
            const uint8_t r = cpc.ay.latch;
            if (r == 13) cpc.env_writes++;
            else if (r >= 8 && r <= 10 && cpc.ay.regs[r] != cpc.pa) cpc.vol_writes++;
        }
        ay8910_data_w(&cpc.ay, cpc_now() >> 3, cpc.pa);
        if (ay8910_queued(&cpc.ay) > AY8910_QUEUE - 8) cpcsnd_due();
        break;
    default: break;
    }
}

static uint8_t ppi_r(int port) {
    switch (port) {
    case 0:                                                     // A: the AY's bus, or what was written
        if (cpc.pctl & 0x10) return cpc.pc >> 6 == 1 ? ay8910_data_r(&cpc.ay) : 0xFF;
        return cpc.pa;
    case 1:                                                     // B: the sync, the maker (Amstrad), 50 Hz, no printer
        return (uint8_t)((cpc.vs ? 1 : 0) | 0x0E | 0x10 | 0x20 | 0x40);
    case 2: return cpc.pc;
    default: return 0xFF;
    }
}

static void ppi_w(int port, uint8_t v) {
    switch (port) {
    case 0:
        cpc.pa = v;
        ay_bus();
        break;
    case 2:
        cpc.pc = v;
        ay_bus();
        break;
    case 3:
        if (v & 0x80) {                                         // the ports' directions: the outputs go to 0
            cpc.pctl = v;
            cpc.pa = 0;
            cpc.pc = 0;
        } else {                                                // one bit of port C
            const uint8_t b = (uint8_t)(1 << (v >> 1 & 7));
            cpc.pc = v & 1 ? cpc.pc | b : cpc.pc & (uint8_t)~b;
            ay_bus();
        }
        break;
    default: break;
    }
}

// ---- the CRTC ----------------------------------------------------------------------------
CPC_HOT void cpc_events(void) {
    cpc.hs_at = cpc.cr[2];
    cpc.line_end = (uint16_t)(cpc.cr[0] + 1);
}

// The interrupts' count starts again at the second horizontal sync after a
// vertical sync begins, as the CPC's documents say (MAME waits for a third:
// test/host.sh -DCPC_VS_HSYNCS=3 compares with it).
#ifndef CPC_VS_HSYNCS
#define CPC_VS_HSYNCS 2
#endif

static CPC_HOT void vsync_check(void) {
    if (cpc.vcc != cpc.cr[7]) {
        cpc.vs_done = false;
        return;
    }
    if (cpc.vs_done || cpc.vs) return;
    cpc.vs_done = true;
    cpc.vs = cpc.cr[3] >> 4 ? cpc.cr[3] >> 4 : 16;
    cpc.vs_wait = CPC_VS_HSYNCS;
    cpc.frames++;
    cpcvid_vsync();
}

static CPC_HOT void crtc_w(uint8_t v) {
    if (cpc.cr_sel > 15) return;
    v &= CR_MASK[cpc.cr_sel];
    const uint8_t old = cpc.cr[cpc.cr_sel];
    if (old == v) return;
    cpc.crtc_writes++;
    cpc.cr[cpc.cr_sel] = v;
    switch (cpc.cr_sel) {
    case 0: case 2: case 3: cpc_events(); break;
    case 7: vsync_check(); break;
    default: break;
    }
}

// the line after this one
static CPC_HOT void line_next(void) {
    cpc.line_t += cpc.line_end;
    if (cpc.vs) cpc.vs--;
    bool frame = false;
    if (cpc.in_adj) {
        cpc.vlc = (cpc.vlc + 1) & 31;
        if (++cpc.adj >= cpc.cr[5]) frame = true;
    } else if (cpc.vlc == cpc.cr[9]) {
        cpc.vlc = 0;
        cpc.ma_row = (cpc.ma_row + cpc.cr[1]) & 0x3FFF;
        if (cpc.vcc == cpc.cr[4]) {
            if (cpc.cr[5]) {
                cpc.in_adj = true;
                cpc.adj = 0;
                cpc.vcc = (cpc.vcc + 1) & 127;
            } else {
                frame = true;
            }
        } else {
            cpc.vcc = (cpc.vcc + 1) & 127;
        }
    } else {
        cpc.vlc = (cpc.vlc + 1) & 31;
    }
    if (frame) {
        cpc.in_adj = false;
        cpc.vcc = cpc.vlc = 0;
        cpc.ma_row = (uint16_t)(cpc.cr[12] << 8 | cpc.cr[13]);
        cpc.vde = true;
    }
    if (cpc.vcc == cpc.cr[6]) cpc.vde = false;
    vsync_check();
    cpc_events();
}

// ---- the gate array ------------------------------------------------------------------------
#define NEVER (~(uint64_t)0)

// (at the end of the horizontal sync that this is called at the start of)
static CPC_HOT void irq_raise(void) { cpc.int_at = cpc.hs_t + (cpc.cr[3] & 15); }

static CPC_HOT uint8_t int_ack(cpcz80_t *z) {
    cpc.gac &= 0x1F;
    cpcz80_set_irq(z, 0);
    return 0xFF;
}

// a horizontal sync: the mode for the next line, and the interrupts, one
// every 52, kept in step by the vertical sync
static CPC_HOT void hsync(void) {
    cpcvid_hsync();
    cpc.hs_t = cpc.line_t + cpc.hs_at;
    cpc.mode = cpc.rmr & 3;
    if (!(cpc.cr[3] & 15)) return;
    if (++cpc.gac >= 52) {
        cpc.gac = 0;
        irq_raise();
    }
    if (cpc.vs_wait && --cpc.vs_wait == 0) {
        if (cpc.gac >= 32) irq_raise();
        cpc.gac = 0;
    }
}

static CPC_HOT void ga_w(uint8_t v) {
    switch (v >> 6) {
    case 0: cpc.pen = v & 0x10 ? 16 : v & 15; break;
    case 1: {
        const uint8_t c = cpc_hw27[v & 31];
        if (cpc.ink[cpc.pen] == c) break;
        cpcvid_catch_up();
        cpc.ink[cpc.pen] = c;
        cpcvid_ink(cpc.pen);
        cpc.out_ink++;
        break;
    }
    case 2:
        if (v & 0x10) {
            cpc.gac = 0;
            cpc.int_at = NEVER;
            cpcz80_set_irq(&cpc.z, 0);
        }
        cpc.rmr = v;
        cpc_banks();
        break;
    default:
        if (cpc.m6128) {
            cpc.ram_cfg = v;
            cpc_banks();
        }
        break;
    }
}

// ---- the ports ---------------------------------------------------------------------------
// Each chip answers when one address line is low, so one OUT can reach two.
// ---- the line's events -------------------------------------------------------------------
static inline uint64_t next_event(void) {
    const uint64_t ev = cpc.line_t + (cpc.phase == 0 && cpc.hs_at < cpc.line_end ? cpc.hs_at : cpc.line_end);
    return cpc.int_at < ev ? cpc.int_at : ev;
}

static CPC_HOT void events_to(uint64_t t) {
    for (uint64_t ev; (ev = next_event()) <= t;) {
        if (ev == cpc.int_at) {
            cpc.int_at = NEVER;
            cpcz80_set_irq(&cpc.z, 1);
        } else if (cpc.phase == 0 && cpc.hs_at < cpc.line_end) {
            hsync();
            cpc.phase = 1;
        } else {
            line_next();
            cpc.phase = 0;
        }
    }
}

static CPC_HOT uint8_t port_in(cpcz80_t *z, uint16_t a) {
    z->at += 2;                                                 // (read in the third microsecond)
    events_to(cpc_now());                                       // (a sync that came since it began)
    if (!(a & 0x4000)) {
        if ((a & 0x0300) == 0x0300) return cpc.cr_sel >= 12 && cpc.cr_sel < 18 ? cpc.cr[cpc.cr_sel] : 0;
        return 0xFF;
    }
    if (!(a & 0x0800)) return ppi_r(a >> 8 & 3);
    if (!(a & 0x0480) && cpc.amsdos && (a & 0x0100)) return a & 1 ? fdc_data_r() : fdc_status();
    return 0xFF;
}

static CPC_HOT void port_out(cpcz80_t *z, uint16_t a, uint8_t v) {
    z->at += 3;                                                 // (the write comes near the instruction's end)
    events_to(cpc_now());
#ifdef CPC_HOST_PICTURE
    if (cpc_host_out) cpc_host_out(a, v);
#endif
    if ((a & 0xC000) == 0x4000) ga_w(v);
    if (!(a & 0x4000)) {
        if (!(a & 0x0300)) cpc.cr_sel = v & 31;
        else if ((a & 0x0300) == 0x0100) crtc_w(v);
    }
    if (!(a & 0x2000)) {
        cpc.rom_sel = v;
        cpc_banks();
    }
    if (!(a & 0x0800)) ppi_w(a >> 8 & 3, v);
    if (!(a & 0x0480) && cpc.amsdos) {
        if (!(a & 0x0100)) {
            cpc.motor = v & 1;
            fdc_motor(cpc.motor);
        } else if (a & 1) {
            fdc_data_w(v);
        }
    }
}

// ---- running -----------------------------------------------------------------------------
CPC_HOT void cpc_run_to(uint64_t until) {
    while (cpc.t < until) {
        const uint64_t ev = next_event(), to = ev < until ? ev : until;
        if (to > cpc.t) {
            const int n = cpcz80_run(&cpc.z, (int)(to - cpc.t));
            cpc.t += (uint64_t)n;
            cpc.z.at = 0;
        }
        events_to(cpc.t);
    }
}

void cpc_key(int k, bool down) {
    if (k < 0 || k >= 80) return;
    if (down) cpc.keys[k >> 3] &= (uint8_t)~(1 << (k & 7));
    else cpc.keys[k >> 3] |= (uint8_t)(1 << (k & 7));
}

void cpc_keys_up(void) { memset(cpc.keys, 0xFF, sizeof cpc.keys); }

void cpc_reset(void) {
    cpc.int_at = NEVER;
    cpcz80_reset(&cpc.z);
    cpc.rmr = 0;
    cpc.ram_cfg = 0;
    cpc.rom_sel = 0;
    cpc.gac = 0;
    cpc.pctl = 0x9B;
    cpc.pa = cpc.pc = 0;
    cpcz80_set_irq(&cpc.z, 0);
    ay8910_reset(&cpc.ay, cpc.t >> 3);
    cpc_banks();
    cpc_events();
}

void cpc_init(bool m6128, uint8_t *ram, const uint8_t *os, const uint8_t *basic, const uint8_t *amsdos) {
    memset(&cpc, 0, sizeof cpc);
    cpc.m6128 = m6128;
    cpc.ram = ram;
    cpc.os = os;
    cpc.basic = basic;
    cpc.amsdos = amsdos;
    memset(ram, 0, m6128 ? 0x20000 : 0x10000);
    cpcz80_init(&cpc.z);
    cpc.z.in = port_in;
    cpc.z.out = port_out;
    cpc.z.ack = int_ack;
    cpc_keys_up();
    const ay8910_config_t cfg = {.clock = 1000000, .type = AY8910_AY, .flags = AY8910_LEGACY_OUTPUT, .port_r = ay_port_r};
    ay8910_init(&cpc.ay, &cfg);
    cpc.ay.mask_reads = 0;                  // (an 8912)
    static const uint8_t CR0[18] = {63, 40, 46, 0x8E, 38, 0, 25, 30, 0, 7};     // (until the firmware sets them)
    memcpy(cpc.cr, CR0, sizeof CR0);
    cpc.vde = true;
    cpc_reset();
    cpcvid_reset();
    fdc_reset();
}
