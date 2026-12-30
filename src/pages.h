// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// pages.h -- the plugin's own pages (32 x 24 letters) and the keyboard on
// the screen, drawn as bands of the console's colours like the CPC's picture.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { C_BLACK = 1, C_GREEN = 2, C_BLUE = 4, C_LBLUE = 5, C_CYAN = 7, C_RED = 8, C_YELLOW = 11, C_GREY = 14, C_WHITE = 15 };

void pg_clear(void);
void pg_text(int row, int col, uint8_t ink, uint8_t paper, const char *s);     // capitals (small letters become them), cut at the edge
void pg_bar(int row, uint8_t paper);                                            // a row's paper
void pg_band(int row, uint8_t *px);     // a row as 8 lines of 256 colours
uint32_t pg_version(void);              // changes with what's on the page

// ---- the keyboard: 7 rows of the screen --------------------------------------------------
#define KB_ROWS 7
void kb_move(int dx, int dy);
int kb_key(void);                       // the CPC's key under the mark
const char *kb_name(int key);           // a key's label, or NULL
// a row of it (0 to 6) as 8 lines of 256 colours; help: the last row; down: the CPC's keys (cpc.keys)
void kb_band(int row, uint8_t *px, const char *help, const uint8_t *down);
uint32_t kb_version(void);
