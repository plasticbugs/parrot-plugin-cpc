// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// pages.c -- see pages.h.
#include "pages.h"

#include <string.h>

#include "cpc.h"
#include "font8.h"

static char ch[24][32];
static uint8_t ink[24][32], pap[24][32];
static uint32_t version = 1;

uint32_t pg_version(void) { return version; }

void pg_clear(void) {
    memset(ch, ' ', sizeof ch);
    memset(ink, C_WHITE, sizeof ink);
    memset(pap, C_BLACK, sizeof pap);
    version++;
}

void pg_text(int row, int col, uint8_t i, uint8_t p, const char *s) {
    if (row < 0 || row > 23) return;
    for (; *s && col < 32; s++, col++) {
        if (col < 0) continue;
        char c = *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s;
        if (c < 32 || c > 95) c = '?';
        ch[row][col] = c;
        ink[row][col] = i;
        pap[row][col] = p;
    }
    version++;
}

void pg_bar(int row, uint8_t p) {
    memset(pap[row], p, 32);
    version++;
}

// the menu's letters, and the CPC's signs that they leave out
static const uint8_t *letter(int c) {
    static const struct { char c; uint8_t g[8]; } MORE[] = {
        {'"', {0x00, 0x36, 0x36, 0x24, 0x00, 0x00, 0x00, 0x00}}, {'@', {0x00, 0x3C, 0x66, 0x6E, 0x6E, 0x60, 0x3E, 0x00}},
        {'[', {0x00, 0x3C, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00}}, {']', {0x00, 0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00}},
        {'^', {0x00, 0x18, 0x3C, 0x66, 0x00, 0x00, 0x00, 0x00}}, {'\\', {0x00, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x00}},
        {'=', {0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00}}, {'<', {0x00, 0x0C, 0x18, 0x30, 0x18, 0x0C, 0x00, 0x00}},
        {'>', {0x00, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x00, 0x00}}, {'$', {0x18, 0x3E, 0x60, 0x3C, 0x06, 0x7C, 0x18, 0x00}},
        {'%', {0x00, 0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00}}, {';', {0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x30, 0x00}},
    };
    for (unsigned i = 0; i < sizeof MORE / sizeof *MORE; i++)
        if (MORE[i].c == c) return MORE[i].g;
    return font8[(c >= 32 && c < 96 ? c : '?') - 32];
}

static void glyph(uint8_t *px, int c, uint8_t i, uint8_t p) {
    const uint8_t *g = letter(c);
    for (int y = 0; y < 8; y++, px += 256)
        for (int x = 0; x < 8; x++) px[x] = g[y] >> (7 - x) & 1 ? i : p;
}

void pg_band(int r, uint8_t *px) {
    for (int c = 0; c < 32; c++) glyph(px + 8 * c, ch[r][c], ink[r][c], pap[r][c]);
}

// ---- the keyboard -------------------------------------------------------------------------
typedef struct {
    uint8_t x, w;                       // in letters
    uint8_t key;
    const char *name;
} kb_t;
#define K(x, w, k, n) {x, w, k, n}
static const kb_t R0[] = {K(0, 3, K_ESC, "ESC"), K(3, 2, K_1, "1"), K(5, 2, K_2, "2"), K(7, 2, K_3, "3"), K(9, 2, K_4, "4"), K(11, 2, K_5, "5"),
                          K(13, 2, K_6, "6"), K(15, 2, K_7, "7"), K(17, 2, K_8, "8"), K(19, 2, K_9, "9"), K(21, 2, K_0, "0"), K(23, 2, K_MINUS, "-"),
                          K(25, 2, K_CARET, "^"), K(27, 2, K_CLR, "CL"), K(29, 3, K_DEL, "DEL")};
static const kb_t R1[] = {K(0, 4, K_TAB, "TAB"), K(4, 2, K_Q, "Q"), K(6, 2, K_W, "W"), K(8, 2, K_E, "E"), K(10, 2, K_R, "R"), K(12, 2, K_T, "T"),
                          K(14, 2, K_Y, "Y"), K(16, 2, K_U, "U"), K(18, 2, K_I, "I"), K(20, 2, K_O, "O"), K(22, 2, K_P, "P"), K(24, 2, K_AT, "@"),
                          K(26, 2, K_LBRACKET, "["), K(28, 4, K_RETURN, "RET")};
static const kb_t R2[] = {K(0, 5, K_CAPS, "CAPS"), K(5, 2, K_A, "A"), K(7, 2, K_S, "S"), K(9, 2, K_D, "D"), K(11, 2, K_F, "F"), K(13, 2, K_G, "G"),
                          K(15, 2, K_H, "H"), K(17, 2, K_J, "J"), K(19, 2, K_K, "K"), K(21, 2, K_L, "L"), K(23, 2, K_COLON, ":"), K(25, 2, K_SEMICOLON, ";"),
                          K(27, 2, K_RBRACKET, "]")};
static const kb_t R3[] = {K(0, 6, K_SHIFT, "SHIFT"), K(6, 2, K_Z, "Z"), K(8, 2, K_X, "X"), K(10, 2, K_C, "C"), K(12, 2, K_V, "V"), K(14, 2, K_B, "B"),
                          K(16, 2, K_N, "N"), K(18, 2, K_M, "M"), K(20, 2, K_COMMA, ","), K(22, 2, K_DOT, "."), K(24, 2, K_SLASH, "/"),
                          K(26, 2, K_BACKSLASH, "\\"), K(28, 4, K_UP, "UP")};
static const kb_t R4[] = {K(0, 5, K_CTRL, "CTRL"), K(5, 5, K_COPY, "COPY"), K(10, 7, K_SPACE, "SPACE"), K(17, 5, K_LEFT, "LEFT"), K(22, 6, K_RIGHT, "RIGHT"),
                          K(28, 4, K_DOWN, "DN")};
static const kb_t R5[] = {K(0, 3, K_F0, "F0"), K(3, 3, K_F1, "F1"), K(6, 3, K_F2, "F2"), K(9, 3, K_F3, "F3"), K(12, 3, K_F4, "F4"), K(15, 3, K_F5, "F5"),
                          K(18, 3, K_F6, "F6"), K(21, 3, K_F7, "F7"), K(24, 3, K_F8, "F8"), K(27, 3, K_F9, "F9"), K(30, 2, K_ENTER, "EN")};
#define N(a) (int)(sizeof a / sizeof *a)
static const struct { const kb_t *k; int n; } KB[6] = {{R0, N(R0)}, {R1, N(R1)}, {R2, N(R2)}, {R3, N(R3)}, {R4, N(R4)}, {R5, N(R5)}};
static int kr = 4, kc = 2;
static uint32_t kbv = 1;

uint32_t kb_version(void) { return kbv; }
int kb_key(void) { return KB[kr].k[kc].key; }

const char *kb_name(int key) {
    for (int r = 0; r < 6; r++)
        for (int i = 0; i < KB[r].n; i++)
            if (KB[r].k[i].key == key) return KB[r].k[i].name;
    return NULL;
}

void kb_move(int dx, int dy) {
    if (dx) kc = (kc + dx + KB[kr].n) % KB[kr].n;
    if (dy) {
        const int mid = 2 * KB[kr].k[kc].x + KB[kr].k[kc].w;
        kr = (kr + dy + 6) % 6;
        int best = 0, d = 999;
        for (int i = 0; i < KB[kr].n; i++) {
            int e = 2 * KB[kr].k[i].x + KB[kr].k[i].w - mid;
            if (e < 0) e = -e;
            if (e < d) d = e, best = i;
        }
        kc = best;
    }
    kbv++;
}

void kb_band(int row, uint8_t *px, const char *help, const uint8_t *down) {
    memset(px, C_BLACK, 8 * 256);
    if (row == 6) {                     // what the buttons do
        for (int c = 0; help[c] && c < 32; c++) glyph(px + 8 * c, help[c], C_GREY, C_BLACK);
        return;
    }
    for (int i = 0; i < KB[row].n; i++) {
        const kb_t *k = &KB[row].k[i];
        const bool here = row == kr && i == kc, held = !(down[k->key >> 3] >> (k->key & 7) & 1);
        const uint8_t p = here ? C_YELLOW : held ? C_GREEN : C_BLUE, t = here || held ? C_BLACK : C_WHITE;
        for (int y = 0; y < 7; y++) memset(px + 256 * y + 8 * k->x, p, (size_t)(8 * k->w - 1));
        const int n = (int)strlen(k->name), x = 8 * k->x + (8 * k->w - 1 - 8 * n) / 2;
        for (int c = 0; c < n; c++) {
            const uint8_t *g = letter(k->name[c]);
            for (int y = 0; y < 7; y++)
                for (int b = 0; b < 8; b++)
                    if (g[y] >> (7 - b) & 1) px[256 * y + x + 8 * c + b + (k->w == 2 && n == 1 ? 1 : 0)] = t;
        }
    }
}
