// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpcz80.h -- the Amstrad CPC's Z80: the kit's lib/z80lite (whole
// instructions, the undocumented flags, WZ, R, the interrupt modes) with
// the CPC's memory and times. A cycle is a microsecond: the gate array
// stretches every instruction to a whole number of them (the time of 1 NOP).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef union {
    uint16_t w;
    struct { uint8_t l, h; } b;
} cpcz80_pair_t;

typedef struct cpcz80 cpcz80_t;

struct cpcz80 {
    // The registers: af.b.h is A and af.b.l is F, and so on. R is r's low 7
    // bits with r7's bit 7 (cpcz80_r).
    cpcz80_pair_t af, bc, de, hl, ix, iy, sp, pc, af2, bc2, de2, hl2, wz;
    uint8_t i, r, r7, im, iff1, iff2, halt;
    uint8_t ei;                         // an EI just ran: no interrupt before the next instruction
    uint8_t q;                          // 0 if the last instruction set the flags, 0x28 if not (SCF, CCF)
    uint8_t attn;                       // (cpcz80_run's: something to look at before the next instruction)
    uint8_t irq, nmi_line, nmi, stop;
    uint8_t edge;                       // the last run ended on an instruction's end exactly,
    uint16_t from;                      // the one here

    // The memory, 16K at a time: where each quarter is read and written. The
    // two differ where a ROM lies over the RAM (a write goes to the RAM).
    const uint8_t *rb[4];
    uint8_t *wb[4];
    int at;                             // the time in this run when the instruction running now began (for the hooks)
    uint8_t (*in)(cpcz80_t *z, uint16_t port);
    void (*out)(cpcz80_t *z, uint16_t port, uint8_t v);
    uint8_t (*ack)(cpcz80_t *z);        // the interrupt's acknowledge: the byte on the data bus
    uint64_t total;                     // microseconds run
    uint32_t idle_cycles;               // of them, in HALT
};

void cpcz80_init(cpcz80_t *z);          // power on: then set the memory and hooks
void cpcz80_reset(cpcz80_t *z);
// whole instructions until at least `cycles` microseconds have passed: how
// many did (the last instruction may run over)
int cpcz80_run(cpcz80_t *z, int cycles);
int cpcz80_step(cpcz80_t *z);
void cpcz80_set_irq(cpcz80_t *z, int state);    // the INT line, a level
void cpcz80_set_nmi(cpcz80_t *z, int state);
void cpcz80_abort(cpcz80_t *z);         // from a hook: the run ends after this instruction
static inline uint8_t cpcz80_r(const cpcz80_t *z) { return (uint8_t)((z->r & 0x7F) | z->r7); }
