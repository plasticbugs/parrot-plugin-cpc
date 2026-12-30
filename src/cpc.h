// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpc.h -- the Amstrad CPC 464 (with the DDI-1 disk drive) and 6128: the
// gate array, the CRTC, the 8255 with the AY and the keyboard behind it,
// the ROMs and RAM banks, and the disk controller (fdc.h). Portable C.
//
// Time is in microseconds, the CPC's own unit: 1 MHz is the CRTC's clock,
// and the gate array makes every instruction a whole number of them
// (cpcz80.h). The machine runs a scan line at a time, with two events in
// each: the horizontal sync, which counts the interrupts, and the line's
// end. The picture follows the beam (cpcvid.h): a line is drawn when its
// sync comes, or up to the beam when the program changes a colour.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ay8910/ay8910.h"
#include "cpcz80.h"

#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define CPC_HOT __attribute__((section(".time_critical.cpc")))
#else
#define CPC_HOT
#endif

// the keyboard's 80 places: row * 8 + bit
enum {
    K_UP = 0, K_RIGHT, K_DOWN, K_F9, K_F6, K_F3, K_ENTER, K_FDOT,
    K_LEFT = 8, K_COPY, K_F7, K_F8, K_F5, K_F1, K_F2, K_F0,
    K_CLR = 16, K_LBRACKET, K_RETURN, K_RBRACKET, K_F4, K_SHIFT, K_BACKSLASH, K_CTRL,
    K_CARET = 24, K_MINUS, K_AT, K_P, K_SEMICOLON, K_COLON, K_SLASH, K_DOT,
    K_0 = 32, K_9, K_O, K_I, K_L, K_K, K_M, K_COMMA,
    K_8 = 40, K_7, K_U, K_Y, K_H, K_J, K_N, K_SPACE,
    K_6 = 48, K_5, K_R, K_T, K_G, K_F, K_B, K_V,
    K_4 = 56, K_3, K_E, K_W, K_S, K_D, K_C, K_X,
    K_1 = 64, K_2, K_ESC, K_Q, K_TAB, K_A, K_CAPS, K_Z,
    K_JUP = 72, K_JDOWN, K_JLEFT, K_JRIGHT, K_JFIRE, K_JFIREB, K_JFIREC, K_DEL,
};
// joystick 1 (player 2) is wired across row 6: 6 5 R T G F
// (fire is the button of a one-button stick)
enum { K_J2UP = K_6, K_J2DOWN = K_5, K_J2LEFT = K_R, K_J2RIGHT = K_T, K_J2FIRE = K_G, K_J2FIREB = K_F };

typedef struct {
    cpcz80_t z;
    uint64_t t;                         // microseconds since power on, at the start of the Z80's run

    // the gate array
    uint8_t pen;                        // the pen selected (16: the border)
    uint8_t ink[17];                    // each pen's colour, 0-26 (the firmware's numbers)
    uint8_t rmr, ram_cfg;               // the mode and ROM register, the 6128's RAM banks
    uint8_t mode;                       // the mode being shown (it changes at a line's sync)
    uint8_t gac;                        // the interrupt counter, 0-51
    uint8_t vs_wait;                    // syncs until a vertical sync resets it

    // the CRTC (a type 0, HD6845S)
    uint8_t cr[18], cr_sel;
    uint8_t vcc, vlc, adj;              // the row, its line, and the vertical adjust's lines
    bool in_adj, vde;                   // in the adjust, in the displayed rows
    uint8_t vs;                         // lines left of the vertical sync
    bool vs_done;                       // (this row has had its sync)
    uint16_t ma_row;                    // the row's first address
    uint64_t line_t;                    // when this line began
    uint64_t int_at;                    // the gate array's next interrupt, when it has one due
    uint8_t phase;                      // which event comes next
    uint16_t hs_at, line_end;           // this line's events, from line_t
    uint64_t hs_t;                      // when the last horizontal sync began

    // the 8255, the AY and the keyboard
    uint8_t pa, pc, pctl;
    uint8_t keys[10];                   // a bit low: down
    ay8910_t ay;
    uint32_t env_writes, vol_writes;    // writes to the AY's register 13, changes of its volumes

    // memory
    uint8_t rom_sel;
    bool m6128;
    uint8_t *ram;                       // 64K, or 128K
    const uint8_t *os, *basic, *amsdos; // 16K each
    uint32_t frames;                    // vertical syncs so far
    uint8_t motor;
    uint32_t out_ink, crtc_writes;      // (counts, for tests)
} cpc_t;

extern cpc_t cpc;

// Power on. ram: 64K for a 464, 128K for a 6128, cleared here.
void cpc_init(bool m6128, uint8_t *ram, const uint8_t *os, const uint8_t *basic, const uint8_t *amsdos);
void cpc_reset(void);
void cpc_run_to(uint64_t t);            // run until t (an instruction may go over)
void cpc_key(int k, bool down);
void cpc_keys_up(void);
void cpc_banks(void);                   // the Z80's memory from the registers (a snapshot sets them)
void cpc_events(void);                  // the line's events from the registers (the same)
static inline uint64_t cpc_now(void) { return cpc.t + (uint64_t)cpc.z.at; }

// The gate array's 32 colour codes as the firmware's 27
extern const uint8_t cpc_hw27[32];

#ifdef CPC_HOST_PICTURE                 // the tests' look at every OUT
extern void (*cpc_host_out)(uint16_t port, uint8_t v);
#endif
