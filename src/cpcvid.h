// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpcvid.h -- the CPC's picture as the console's: the beam's lines drawn as
// they pass, in the console's 15 colours, fitted into 256 x 192 and handed
// on a band of 8 lines at a time.
//
// The CPC's screen is what the program makes it: usually 40 characters by
// 200 lines (320 pixels in mode 1), often 32 by 192, sometimes the whole
// TV. The view is chosen from what the CRTC shows:
//
//   up to 32 characters wide   pixel for pixel, in the middle
//   up to 40                   5 columns to 4
//   more                       3 columns to 2
//   up to 192 lines            line for line; more, a line dropped now and then
//
// or, close up, pixel for pixel in a window that moves.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { VIEW_FIT = 0, VIEW_CLOSE };

typedef struct {
    // set by the plugin
    uint8_t view;                       // VIEW_*
    int16_t pan_x, pan_y;               // the close-up's place: mode 1 pixels (8 at a time) and lines, from the picture's corner
    bool want;                          // draw the next picture (looked at when each one starts)
    void (*band)(int r, const uint8_t *px);     // 8 lines of 256 pixels, the console's colours, bands 0 to 23 in turn
    void (*done)(uint8_t border);       // the picture is whole
    // what the last picture was
    uint8_t border;                     // the border's colour, the console's
    uint8_t wide, mode;                 // characters across, the mode of its middle
    uint16_t lines;
    uint32_t pictures;
} cpcvid_t;
extern cpcvid_t cpcvid;

void cpcvid_init(void);                 // the tables, once
void cpcvid_reset(void);
void cpcvid_pan(int dx, int dy);        // move the close-up
// from cpc.c
void cpcvid_vsync(void);
void cpcvid_hsync(void);                // a line is over (before the new sync is noted)
void cpcvid_catch_up(void);             // a colour is about to change: draw up to the beam
void cpcvid_ink(int pen);               // it has
// The console's colours for a set of the CPC's (a bit each): map[27]
void cpcvid_map(uint32_t used, uint8_t *map);

#ifdef CPC_HOST_PICTURE                 // the tests' picture: the CPC's colours, 48 characters by 272 lines
#define HOST_W 768
#define HOST_H 272
extern uint8_t cpcvid_host[HOST_H][HOST_W];     // colours 0-26, at mode 2's width
extern bool cpcvid_host_on;
#endif
