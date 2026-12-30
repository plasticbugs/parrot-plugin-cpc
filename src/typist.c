// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// typist.c -- see typist.h.
#include "typist.h"

#include <stdint.h>
#include <string.h>

#include "cpc.h"

// the keys with their two characters, a UK CPC's keyboard
static const struct { uint8_t key; char plain, shifted; } KEYS[] = {
    {K_1, '1', '!'}, {K_2, '2', '"'}, {K_3, '3', '#'}, {K_4, '4', '$'}, {K_5, '5', '%'},
    {K_6, '6', '&'}, {K_7, '7', '\''}, {K_8, '8', '('}, {K_9, '9', ')'}, {K_0, '0', '_'},
    {K_MINUS, '-', '='}, {K_CARET, '^', 0}, {K_AT, '@', '|'}, {K_LBRACKET, '[', '{'},
    {K_RBRACKET, ']', '}'}, {K_COLON, ':', '*'}, {K_SEMICOLON, ';', '+'}, {K_COMMA, ',', '<'},
    {K_DOT, '.', '>'}, {K_SLASH, '/', '?'}, {K_BACKSLASH, '\\', '`'}, {K_SPACE, ' ', 0},
    {K_RETURN, '\n', 0}, {K_TAB, '\t', 0}, {K_ESC, 27, 0}, {K_DEL, 8, 0},
};
static const uint8_t LETTERS[26] = {K_A, K_B, K_C, K_D, K_E, K_F, K_G, K_H, K_I, K_J, K_K, K_L, K_M,
                                    K_N, K_O, K_P, K_Q, K_R, K_S, K_T, K_U, K_V, K_W, K_X, K_Y, K_Z};

int cpc_char_key(int c, bool *shift) {
    *shift = false;
    if (c >= 'a' && c <= 'z') return LETTERS[c - 'a'];
    if (c >= 'A' && c <= 'Z') {
        *shift = true;
        return LETTERS[c - 'A'];
    }
    for (unsigned i = 0; c && i < sizeof KEYS / sizeof *KEYS; i++) {
        if (KEYS[i].plain == c) return KEYS[i].key;
        if (KEYS[i].shifted == c) {
            *shift = true;
            return KEYS[i].key;
        }
    }
    return -1;
}

static char text[64];
static int at, wait, step, down;
static bool down_shift;

void typist_start(const char *t, int w) {
    strncpy(text, t, sizeof text - 1);
    at = step = 0;
    wait = w;
    down = -1;
}

bool typist_busy(void) { return text[at] || down >= 0; }

void typist_frame(void) {
    if (!typist_busy()) return;
    if (wait) {
        wait--;
        return;
    }
    // two frames down, two up: the firmware looks at the keys 50 times a second
    if (step == 0) {
        down = cpc_char_key((uint8_t)text[at], &down_shift);
        if (down >= 0) {
            if (down_shift) cpc_key(K_SHIFT, true);
            cpc_key(down, true);
        }
    } else if (step == 2) {
        if (down >= 0) cpc_key(down, false);
        cpc_key(K_SHIFT, false);
        down = -1;
        at++;
    }
    step = (step + 1) & 3;
}
