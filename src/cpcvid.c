// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// cpcvid.c -- see cpcvid.h.
#include "cpcvid.h"

#include <string.h>

#include "cpc.h"
#include "cvscale.h"

cpcvid_t cpcvid;

// ---- the colours ---------------------------------------------------------------------------
// Each of the CPC's 27 colours, by family, as the console's: the nearest
// first, then what it takes when another colour on the screen has that one.
// (1 black 2 green 3 light green 4 blue 5 light blue 6 dark red 7 cyan 8 red
// 9 light red 10 dark yellow 11 light yellow 12 dark green 13 magenta 14 grey 15 white)
static const uint8_t NEAR[27][5] = {
    {1, 1, 1, 1, 1},     // 0 black
    {4, 5, 13, 12, 1},   // 1 blue
    {4, 5, 7, 13, 14},   // 2 bright blue
    {6, 8, 13, 9, 10},   // 3 red
    {13, 6, 4, 5, 8},    // 4 magenta
    {5, 13, 4, 7, 14},   // 5 mauve
    {8, 6, 9, 13, 10},   // 6 bright red
    {13, 8, 9, 6, 5},    // 7 purple
    {13, 9, 5, 8, 14},   // 8 bright magenta
    {12, 2, 3, 10, 7},   // 9 green
    {7, 12, 5, 2, 14},   // 10 cyan
    {5, 7, 4, 14, 3},    // 11 sky blue
    {10, 12, 11, 9, 14}, // 12 yellow (olive)
    {14, 11, 15, 7, 10}, // 13 white (grey)
    {5, 7, 14, 4, 13},   // 14 pastel blue
    {9, 10, 8, 11, 6},   // 15 orange
    {9, 13, 11, 8, 14},  // 16 pink
    {13, 9, 14, 5, 11},  // 17 pastel magenta
    {2, 3, 12, 7, 11},   // 18 bright green
    {2, 3, 7, 12, 14},   // 19 sea green
    {7, 5, 3, 14, 15},   // 20 bright cyan
    {3, 2, 11, 12, 10},  // 21 lime
    {3, 2, 7, 11, 14},   // 22 pastel green
    {7, 14, 5, 3, 15},   // 23 pastel cyan
    {11, 10, 15, 3, 14}, // 24 bright yellow
    {11, 15, 14, 10, 3}, // 25 pastel yellow
    {15, 14, 11, 7, 3},  // 26 bright white
};
// who keeps a colour two of them want: the ones nearest to it first
static const uint8_t FIRST[27] = {0, 26, 6, 18, 24, 2, 20, 13, 8, 3, 9, 1, 15, 12, 22, 11, 16, 21, 14, 7, 5, 25, 4, 10, 23, 19, 17};

void cpcvid_map(uint32_t used, uint8_t *map) {
    uint32_t taken = 0;
    uint32_t left = 0;
    for (int c = 0; c < 27; c++) map[c] = NEAR[c][0];
    for (int i = 0; i < 27; i++) {
        const int c = FIRST[i];
        if (!(used >> c & 1)) continue;
        if (taken >> NEAR[c][0] & 1) left |= 1u << c;
        else taken |= 1u << NEAR[c][0];
    }
    for (int i = 0; left && i < 27; i++) {
        const int c = FIRST[i];
        if (!(left >> c & 1)) continue;
        left &= ~(1u << c);
        for (int k = 1; k < 5; k++)
            if (!(taken >> NEAR[c][k] & 1)) {
                map[c] = NEAR[c][k];
                taken |= 1u << NEAR[c][k];
                break;
            }
    }
}

// ---- the state -----------------------------------------------------------------------------
static struct {
    // the view being drawn: where it is in the beam's picture (characters
    // from a line's sync, lines from the frame's), and how it's scaled
    int16_t x0, y0, h;                  // its corner and its lines
    uint8_t wc;                         // its characters across: 32, 40, 48, or 16 (mode 2, close up)
    bool hires;
    uint16_t merges;                    // lines to lose
    // the picture going by
    bool on;                            // it's being drawn
    int16_t y;                          // lines since the vertical sync
    int16_t seg;                        // the next character of this line to draw, from the view's left
    uint8_t row;                        // bands given
    uint8_t nb;                         // lines in the band being made
    int16_t drawn;                      // the view's lines done
    bool single;                        // this line has pixels one wide (not mode 0's, two)
    // what the CRTC showed: this frame's box and the last one's
    int16_t bx0, bx1, by0, by1;
    int16_t last[4];
    uint8_t still, unlike;              // frames it has stayed the same, or away from the view's
    int16_t fit[4];                     // the box the view was made for
    uint8_t fit_view;
    int16_t fit_px, fit_py;
    bool fit_hires;
    // the colours
    uint32_t used;                      // the CPC's colours seen on the screen lately
    uint32_t used_now;
    uint8_t map[27];
    bool pens_new;                      // the byte tables below are out of date
    uint8_t tab_mode;
    uint8_t hi_frames;
} v;

static uint32_t tab[256];               // a screen byte's four pixels (mode 1's width), the console's colours
static uint32_t tab2[2][16];            // half a mode 2 byte's four, close up; [0] the high half
static uint8_t pens0[256][2];           // a byte's pens in mode 0
static uint8_t pens1[256];              // in mode 1: the pens in it, a bit each
static uint32_t line[2 * 48 + 2];       // a line, 8 pixels a character
static uint8_t out[4][256] __attribute__((aligned(4)));     // the last lines made, 256 wide: a ring
static uint8_t band[8][256] __attribute__((aligned(4)));

#ifdef CPC_HOST_PICTURE
uint8_t cpcvid_host[HOST_H][HOST_W];
bool cpcvid_host_on;
#endif

void cpcvid_init(void) {
    for (int b = 0; b < 256; b++) {
        pens0[b][0] = (uint8_t)((b >> 7 & 1) | (b >> 3 & 1) << 1 | (b >> 5 & 1) << 2 | (b >> 1 & 1) << 3);
        pens0[b][1] = (uint8_t)((b >> 6 & 1) | (b >> 2 & 1) << 1 | (b >> 4 & 1) << 2 | (b & 1) << 3);
        uint8_t m = 0;
        for (int p = 0; p < 4; p++) m |= (uint8_t)(1 << ((b >> (7 - p) & 1) | (b >> (3 - p) & 1) << 1));
        pens1[b] = m;
    }
}

static CPC_HOT void colours(void) {
    // the byte tables, for the pens as they are now
    uint8_t c[17];
    for (int i = 0; i < 17; i++) c[i] = v.map[cpc.ink[i]];
    v.pens_new = false;
    v.tab_mode = cpc.mode;
    switch (cpc.mode) {
    case 0:
    case 3:
        for (int b = 0; b < 256; b++) {
            const int k = cpc.mode ? 3 : 15;
            const uint32_t l = c[pens0[b][0] & k], r = c[pens0[b][1] & k];
            tab[b] = l | l << 8 | r << 16 | r << 24;
        }
        break;
    case 1: {
        uint32_t hi[16], lo[16];        // (a pen is a bit of each half: the tables are made from the halves)
        for (int n = 0; n < 16; n++) {
            hi[n] = lo[n] = 0;
            for (int p = 0; p < 4; p++) {
                if (n >> (3 - p) & 1) hi[n] |= 1u << 8 * p, lo[n] |= 2u << 8 * p;
            }
        }
        uint8_t four[4] = {c[0], c[1], c[2], c[3]};
        for (int b = 0; b < 256; b++) {
            const uint32_t p = hi[b >> 4] | lo[b & 15];
            tab[b] = (uint32_t)four[p & 3] | (uint32_t)four[p >> 8 & 3] << 8 | (uint32_t)four[p >> 16 & 3] << 16 | (uint32_t)four[p >> 24] << 24;
        }
        break;
    }
    default:                            // mode 2: two pixels to one, ink over paper
        for (int b = 0; b < 256; b++) {
            uint32_t w = 0;
            for (int p = 0; p < 4; p++) w |= (uint32_t)(b >> (6 - 2 * p) & 3 ? c[1] : c[0]) << 8 * p;
            tab[b] = w;
        }
        for (int n = 0; n < 16; n++) {
            uint32_t w = 0;
            for (int p = 0; p < 4; p++) w |= (uint32_t)(n >> (3 - p) & 1 ? c[1] : c[0]) << 8 * p;
            tab2[0][n] = w;
        }
        break;
    }
}

// ---- the view ------------------------------------------------------------------------------
static void view_make(const int16_t *box, bool hires) {
    const int w = box[1] - box[0], h = box[3] - box[2];
    memcpy(v.fit, box, sizeof v.fit);
    v.fit_view = cpcvid.view;
    v.fit_px = cpcvid.pan_x;
    v.fit_py = cpcvid.pan_y;
    v.fit_hires = hires;
    v.hires = false;
    if (cpcvid.view == VIEW_CLOSE) {
        v.hires = hires;
        v.wc = hires ? 16 : 32;
        const int mx = w > v.wc ? w - v.wc : 0, my = h > 192 ? h - 192 : 0;
        int px = cpcvid.pan_x / 8, py = cpcvid.pan_y;
        px = px < 0 ? 0 : px > mx ? mx : px;
        py = py < 0 ? 0 : py > my ? my : py;
        cpcvid.pan_x = (int16_t)(px * 8);
        cpcvid.pan_y = (int16_t)py;
        v.x0 = (int16_t)(w > v.wc ? box[0] + px : box[0] - (v.wc - w) / 2);
        v.y0 = (int16_t)(h > 192 ? box[2] + py : box[2] - (192 - h) / 2);
        v.h = 192;
        v.merges = 0;
        return;
    }
    v.wc = w <= 32 ? 32 : w <= 41 ? 40 : 48;
    v.x0 = (int16_t)(box[0] - (v.wc - w) / 2);
    if (h <= 192) {
        v.h = 192;
        v.y0 = (int16_t)(box[2] - ((192 - h) / 2 & ~7));
    } else {
        v.h = (int16_t)(h > 272 ? 272 : h);
        v.y0 = (int16_t)(box[2] + (h - v.h) / 2);
    }
    v.merges = (uint16_t)(v.h - 192);
}

// is the view's line y one with the next?
static CPC_HOT bool merged(int y) {
    const int m = v.merges;
    if (!m) return false;
    const int rows = v.h / 8;
    if (m <= rows) {                    // a row of characters' last two lines, in rows spread evenly
        if ((y & 7) != 6) return false;
        const int r = y / 8;
        return (r * m + rows / 2) / rows != ((r + 1) * m + rows / 2) / rows && r < rows;
    }
    // spread over the lines (never two in a row: m is less than half)
    return ((y + 1) * m) / (v.h - 1) != (y * m) / (v.h - 1);
}

// ---- drawing -------------------------------------------------------------------------------
// the line's characters up to `to` (from the view's left), in the colours and mode as they are
static CPC_HOT void draw(int to) {
    if (to > v.wc) to = v.wc;
    int x = v.seg;
    if (x >= to) return;
    v.seg = (int16_t)to;
    if (v.pens_new || v.tab_mode != cpc.mode) colours();
    if (cpc.mode == 1 || cpc.mode == 2) v.single = true;
    const uint32_t bc = v.map[cpc.ink[16]] * 0x01010101u;
    // the CRTC's character at the view's left: it counts from this line's start
    const int c0 = v.x0 - (int)(int64_t)(cpc.line_t - cpc.hs_t);
    const bool shown = cpc.vde && v.y >= 0;
    const int r1 = shown ? cpc.cr[1] : 0;
    uint32_t *d = line + 2 * x;
    int c = c0 + x;
    const int n = to - x, end = c + n;
    while (c < end && c < 0) *d++ = bc, *d++ = bc, c++;
    if (c < end && c < r1) {
        const uint8_t *const bank = cpc.ram + ((cpc.ma_row & 0x3000) << 2 | (cpc.vlc & 7) << 11);
        const int stop = end < r1 ? end : r1;
        if (v.hires && cpc.mode == 2) {
            for (; c < stop; c++) {     // (16 characters: twice the room each)
                const uint8_t *p = bank + (((cpc.ma_row + c) & 0x3FF) << 1);
                uint32_t *const e = line + 4 * (c - c0);
                e[0] = tab2[0][p[0] >> 4];
                e[1] = tab2[0][p[0] & 15];
                e[2] = tab2[0][p[1] >> 4];
                e[3] = tab2[0][p[1] & 15];
            }
        } else if (((cpc.ma_row + c) & 0x3FF) + (stop - c) <= 0x400) {
            const uint8_t *p = bank + (((cpc.ma_row + c) & 0x3FF) << 1);
            for (; c < stop; c++, p += 2) {
                *d++ = tab[p[0]];
                *d++ = tab[p[1]];
            }
        } else {
            for (; c < stop; c++) {
                const uint8_t *p = bank + (((cpc.ma_row + c) & 0x3FF) << 1);
                *d++ = tab[p[0]];
                *d++ = tab[p[1]];
            }
        }
        // the colours it used, from a few of its bytes
        const uint8_t *const p = bank + (((cpc.ma_row + ((v.y * 7) & 31)) & 0x3FF) << 1);
        if (cpc.mode == 0) {
            v.used_now |= 1u << cpc.ink[pens0[p[0]][0]] | 1u << cpc.ink[pens0[p[0]][1]];
            v.used_now |= 1u << cpc.ink[pens0[p[17]][0]] | 1u << cpc.ink[pens0[p[17]][1]];
        } else if (cpc.mode == 1) {
            const uint8_t m = pens1[p[0]] | pens1[p[1]] | pens1[p[17]];
            for (int i = 0; i < 4; i++)
                if (m >> i & 1) v.used_now |= 1u << cpc.ink[i];
        } else {
            v.used_now |= 1u << cpc.ink[0] | 1u << cpc.ink[1];
        }
    }
    if (v.hires && cpc.mode == 2) {
        for (; c < end; c++) line[4 * (c - c0)] = line[4 * (c - c0) + 1] = line[4 * (c - c0) + 2] = line[4 * (c - c0) + 3] = bc;
    } else {
        for (; c < end; c++) *d++ = bc, *d++ = bc;
    }
}

// line[] as 256 pixels
static CPC_HOT void squeeze(uint8_t *out256) {
    if (v.wc == 32 || v.wc == 16) {
        memcpy(out256, line, 256);
        return;
    }
    if (!v.single && v.wc == 40) {      // 5 to 4, of mode 0's double pixels: the same picks, known beforehand
        const uint32_t *w = line;
        uint32_t *o = (uint32_t *)(void *)out256;
        for (int i = 0; i < 16; i++, w += 5, o += 4) {
            o[0] = (w[0] & 0xFFFFFF) | w[1] << 24;
            o[1] = (w[1] >> 8 & 0xFFFF) | w[2] << 16;
            o[2] = w[2] >> 16 | (w[3] & 0xFF) << 16 | (w[3] & 0xFF0000) << 8;
            o[3] = w[3] >> 24 | (w[4] & 0xFF) << 8 | (w[4] & 0xFFFF0000);
        }
        return;
    }
    if (!v.single) {                    // 3 to 2
        const uint32_t *w = line;
        uint32_t *o = (uint32_t *)(void *)out256;
        for (int i = 0; i < 32; i++, w += 3, o += 2) {
            o[0] = (w[0] & 0xFFFFFF) | w[1] << 24;
            o[1] = w[1] >> 16 | (w[2] & 0xFF) << 16 | (w[2] & 0xFF000000);
        }
        return;
    }
    const uint8_t *s = (const uint8_t *)line;
    uint8_t *o = out256;
    if (v.wc == 40) {                   // 5 to 4: the 2nd and 3rd become one
        for (int i = 0; i < 64; i++, s += 5, o += 4) {
            o[0] = s[0];
            o[1] = s[1] == s[2] ? s[1] : cvscale_pick(s[1], s[2], s[0], s[3]);
            o[2] = s[3];
            o[3] = s[4];
        }
    } else {                            // 3 to 2
        for (int i = 0; i < 128; i++, s += 3, o += 2) {
            o[0] = s[0];
            o[1] = cvscale_pick(s[1], s[2], s[0], s[3]);
        }
    }
}

static CPC_HOT void emit(const uint8_t *l) {
    if (v.row >= 24) return;
    memcpy(band[v.nb], l, 256);
    if (++v.nb < 8) return;
    v.nb = 0;
    cpcvid.band(v.row, band[0]);
    if (++v.row == 24) {
        v.on = false;
        cpcvid.pictures++;
        cpcvid.done(cpcvid.border);
    }
}

// two lines as one: a stroke in either stays. cvscale_pick(), four pixels at
// a time (the colours are below 16, so a difference fits in half a byte).
static CPC_HOT void merge(const uint8_t *before, const uint8_t *a, const uint8_t *b, const uint8_t *after, uint8_t *o) {
#define UNLIKE(p, q) ((((p) ^ (q)) + 0x0F0F0F0Fu) & 0x10101010u)
    for (int x = 0; x < 256; x += 4) {
        const uint32_t wa = *(const uint32_t *)(const void *)(a + x), wb = *(const uint32_t *)(const void *)(b + x);
        uint32_t w = wa;
        if (wa != wb) {
            const uint32_t wu = *(const uint32_t *)(const void *)(before + x), wd = *(const uint32_t *)(const void *)(after + x);
            uint32_t m = UNLIKE(wb, wu) & UNLIKE(wb, wd) & ~(UNLIKE(wa, wu) & UNLIKE(wa, wd));
            m -= m >> 4;                // (10 to 0F)
            w = (wa & ~m) | (wb & m);
        }
        *(uint32_t *)(void *)(o + x) = w;
    }
}

static CPC_HOT void line_done(void) {
    // the view's line v.drawn is in line[]
    const int k = v.drawn++;
    squeeze(out[k & 3]);
    if (!v.merges) {
        emit(out[k & 3]);
        return;
    }
    // a pair waits for the line after it, so that both sides are known
    if (k >= 1 && merged(k - 1)) {
        if (k + 1 < v.h) return;
        emit(out[(k - 1) & 3]);         // (the last pair: its first line)
        return;
    }
    if (k >= 2 && merged(k - 2)) {
        static uint8_t m[256] __attribute__((aligned(4)));
        const int a = k - 2;
        merge(out[(a - 1) & 3], out[a & 3], out[(a + 1) & 3], out[k & 3], m);
        emit(m);
    }
    if (!merged(k)) emit(out[k & 3]);
}

// ---- the beam ------------------------------------------------------------------------------
CPC_HOT void cpcvid_catch_up(void) {
    if (!v.on || v.y < v.y0 || v.y >= v.y0 + v.h) return;
    draw((int)(int64_t)(cpc_now() - cpc.hs_t) - v.x0);
}

void cpcvid_ink(int pen) {
    (void)pen;
    v.pens_new = true;
}

#ifdef CPC_HOST_PICTURE
static void host_line(void) {
    // the whole line in the CPC's colours (colour changes inside a line aren't kept)
    const int y = v.y - 34;
    if (!cpcvid_host_on || y < 0 || y >= HOST_H) return;
    const int c0 = 14 - (int)(int64_t)(cpc.line_t - cpc.hs_t);
    for (int i = 0; i < 48; i++) {
        const int c = c0 + i;
        uint8_t *o = cpcvid_host[y] + 16 * i;
        if (!cpc.vde || c < 0 || c >= cpc.cr[1]) {
            memset(o, cpc.ink[16], 16);
            continue;
        }
        const uint8_t *p = cpc.ram + ((cpc.ma_row & 0x3000) << 2 | (cpc.vlc & 7) << 11 | ((cpc.ma_row + c) & 0x3FF) << 1);
        for (int b = 0; b < 2; b++, o += 8)
            for (int x = 0; x < 8; x++) {
                const int q = p[b];
                int pen;
                switch (cpc.mode) {
                case 0: pen = pens0[q][x / 4]; break;
                case 1: pen = (q >> (7 - x / 2) & 1) | (q >> (3 - x / 2) & 1) << 1; break;
                case 2: pen = q >> (7 - x) & 1; break;
                default: pen = pens0[q][x / 4] & 3; break;
                }
                o[x] = cpc.ink[pen];
            }
    }
}
#endif

CPC_HOT void cpcvid_hsync(void) {
    // what the CRTC shows on this line
    if (cpc.vde && cpc.cr[1]) {
        const int x = (int)(int64_t)(cpc.line_t - cpc.hs_t);
        if (x < v.bx0) v.bx0 = (int16_t)x;
        if (x + cpc.cr[1] > v.bx1) v.bx1 = (int16_t)(x + cpc.cr[1]);
        if (v.y < v.by0) v.by0 = v.y;
        v.by1 = (int16_t)(v.y + 1);
        if (cpc.mode == 2) v.hi_frames |= 1;
    }
#ifdef CPC_HOST_PICTURE
    host_line();
#endif
    if (v.on && v.y >= v.y0 && v.y < v.y0 + v.h) {
        draw(v.wc);
        v.seg = 0;
        line_done();
        v.single = false;
    }
    if (v.y < 400) v.y++;
}

CPC_HOT void cpcvid_vsync(void) {
    // a picture cut short: its last lines are the border
    if (v.on) {
        const uint32_t bc = v.map[cpc.ink[16]] * 0x01010101u;
        for (int i = 0; i < 96; i++) line[i] = bc;
        while (v.on && v.drawn < v.h) line_done();
        while (v.on) emit(out[(v.drawn - 1) & 3]);
    }
    // the box it was, and the view for the next
    const int16_t box[4] = {v.bx0, v.bx1, v.by0, v.by1};
    if (v.bx1 > v.bx0 && v.by1 > v.by0) {
        if (memcmp(box, v.last, sizeof box)) {
            memcpy(v.last, box, sizeof box);
            v.still = 0;
        } else if (v.still < 255) {
            v.still++;
        }
        const bool hi = v.hi_frames & 1;
        const int dw = (box[1] - box[0]) - (v.fit[1] - v.fit[0]), dh = (box[3] - box[2]) - (v.fit[3] - v.fit[2]);
        const int dx = box[0] - v.fit[0], dy = box[2] - v.fit[2];
        const bool asked = cpcvid.view != v.fit_view || cpcvid.pan_x != v.fit_px || cpcvid.pan_y != v.fit_py || hi != v.fit_hires;
        // a small move is the program scrolling with the CRTC: the view stays still
        const bool small = dw >= -1 && dw <= 1 && dh >= -8 && dh <= 8 && dx >= -2 && dx <= 2 && dy >= -8 && dy <= 8;
        if (memcmp(box, v.fit, sizeof box) || asked) {
            if (asked || v.still >= (small ? 50 : 3)) view_make(memcmp(box, v.fit, sizeof box) && v.still < 3 ? v.fit : box, hi);
        }
        cpcvid.wide = (uint8_t)(box[1] - box[0]);
        cpcvid.lines = (uint16_t)(box[3] - box[2]);
        cpcvid.mode = cpc.mode;
    }
    v.hi_frames = 0;
    v.bx0 = v.by0 = 1000;
    v.bx1 = v.by1 = -1000;
    // the colours in use: a new set is a new map
    v.used_now |= 1u << cpc.ink[16];
    const uint32_t was = v.used;
    if (cpcvid.pictures % 64 == 0) v.used = v.used_now;
    else v.used |= v.used_now;
    if (v.used != was) {
        cpcvid_map(v.used, v.map);
        v.pens_new = true;
    }
    if (cpcvid.pictures % 64 == 63 || cpcvid.pictures % 64 == 0) v.used_now = 0;
    cpcvid.border = v.map[cpc.ink[16]];
    v.y = 0;
    v.seg = 0;
    v.row = v.nb = 0;
    v.drawn = 0;
    v.on = cpcvid.want && cpcvid.band;
}

void cpcvid_pan(int dx, int dy) {
    cpcvid.pan_x = (int16_t)(cpcvid.pan_x + dx);
    cpcvid.pan_y = (int16_t)(cpcvid.pan_y + dy);
}

void cpcvid_reset(void) {
    memset(&v, 0, sizeof v);
    static const int16_t USUAL[4] = {18, 58, 72, 272};
    view_make(USUAL, false);
    v.bx0 = v.by0 = 1000;
    v.bx1 = v.by1 = -1000;
    cpcvid_map(0, v.map);
    v.pens_new = true;
}
