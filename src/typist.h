// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// typist.h -- types text on the CPC's keyboard: the command that starts a
// disk. Keys go down and up through the matrix, as a person's would.
#pragma once
#include <stdbool.h>

int cpc_char_key(int c, bool *shift);   // the key that types a character (ASCII), or -1
void typist_start(const char *text, int wait);  // after `wait` frames; '\n' is RETURN
void typist_frame(void);                // once a frame of the CPC's
bool typist_busy(void);
