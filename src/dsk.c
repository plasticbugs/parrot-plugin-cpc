// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// dsk.c -- see dsk.h.
#include "dsk.h"

#include <string.h>

static uint32_t rd16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }

bool dsk_open(dsk_t *d, uint8_t *data, uint32_t size) {
    uint8_t *const dirty = d->dirty;
    memset(d, 0, sizeof *d);
    d->dirty = dirty;
    if (size < 512) return false;
    if (!memcmp(data, "EXTENDED", 8)) d->extended = true;
    else if (memcmp(data, "MV - ", 5)) return false;
    d->data = data;
    d->size = size;
    d->tracks = data[0x30];
    d->sides = data[0x31] == 2 ? 2 : 1;
    uint32_t at = 0x100;
    for (int i = 0; i < d->tracks * d->sides; i++) {
        const int t = i / d->sides, s = i % d->sides;
        const uint32_t len = d->extended ? (0x34 + i < 0x100 ? data[0x34 + i] * 256u : 0) : rd16(data + 0x32);
        if (!len) continue;
        if (at + 0x100 > size) break;
        if (t < DSK_TRACKS && !memcmp(data + at, "Track-Info", 10)) d->at[t][s] = at;
        at += len;
    }
    if (d->tracks > DSK_TRACKS) d->tracks = DSK_TRACKS;
    return true;
}

int dsk_sectors(const dsk_t *d, int track, int side) {
    if (!d->data || track < 0 || track >= d->tracks || side >= d->sides) return 0;
    const uint32_t at = d->at[track][side];
    if (!at) return 0;
    int n = d->data[at + 0x15];
    if (n > 29) n = 29;                 // (as many as fit in the block)
    // some images have two turns of a track: more than a track holds, its
    // second half's sectors the first's again
    const uint8_t *e = d->data + at + 0x18;
    if (n >= 4 && !(n & 1) && !memcmp(e, e + 4 * n, 4u * n)) {
        uint32_t sum = 0;
        for (int k = 0; k < n; k++) sum += 62 + (128u << (e[8 * k + 3] > 5 ? 5 : e[8 * k + 3]));
        if (sum > 6300) n /= 2;
    }
    return n;
}

bool dsk_sector(const dsk_t *d, int track, int side, int i, dsk_sector_t *s) {
    if (i < 0 || i >= dsk_sectors(d, track, side)) return false;
    const uint32_t base = d->at[track][side];
    const uint8_t *t = d->data + base;
    uint32_t at = base + 0x100;
    for (int k = 0;; k++) {
        const uint8_t *e = t + 0x18 + 8 * k;
        uint32_t len = d->extended ? rd16(e + 6) : 128u << (t[0x14] > 6 ? 6 : t[0x14]);
        if (!d->extended && t[0x14] >= 6) len = 0x1800;         // (8K sectors: what fits a track)
        if (k < i) {
            at += len;
            continue;
        }
        if (at >= d->size) len = 0;
        else if (at + len > d->size) len = d->size - at;
        *s = (dsk_sector_t){e[0], e[1], e[2], e[3], e[4], e[5], at, len};
        return true;
    }
}

void dsk_touch(dsk_t *d, uint32_t at, uint32_t len) {
    d->writes++;
    if (!d->dirty || !len) return;
    for (uint32_t k = at >> 9; k <= (at + len - 1) >> 9; k++) d->dirty[k >> 3] |= (uint8_t)(1 << (k & 7));
}

// ---- the directory -----------------------------------------------------------------------
static bool by_id(const dsk_t *d, int track, int r, dsk_sector_t *s) {
    for (int i = 0; dsk_sector(d, track, 0, i, s); i++)
        if (s->r == r && s->len >= 512) return true;
    return false;
}

// a 1K block of the disk, half k of it (0 or 1)
static const uint8_t *block(const dsk_t *d, int first, int track0, int spt, int b, int k) {
    const int sec = b * 2 + k;
    dsk_sector_t s;
    return by_id(d, track0 + sec / spt, first + sec % spt, &s) ? d->data + s.at : NULL;
}

static int up(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

// how well a file's name fits the image's: letters of it in a row from a
// word's start, or the words' first letters
static int likeness(const char *name, const char *title) {
    char stem[9];
    int n = 0;
    for (; name[n] && name[n] != '.' && n < 8; n++) stem[n] = (char)up((uint8_t)name[n]);
    stem[n] = 0;
    int best = 0;
    char first[16];
    int nf = 0;
    bool word = true;
    for (const char *p = title; *p && *p != '('; p++) {
        const bool alnum = (up((uint8_t)*p) >= 'A' && up((uint8_t)*p) <= 'Z') || (*p >= '0' && *p <= '9');
        if (alnum && word) {
            if (nf < 15) first[nf++] = (char)up((uint8_t)*p);
            int k = 0;
            for (const char *q = p; *q && *q != '(' && k < n; q++) {
                if (*q == ' ' || *q == '\'' || *q == '-') continue;
                if (up((uint8_t)*q) != stem[k]) break;
                k++;
            }
            if (k > best) best = k;
        }
        word = !alnum && *p != '\'';
    }
    first[nf] = 0;
    if (nf >= 2 && n >= nf && !strncmp(stem, first, (size_t)nf) && nf > best) best = nf + 1;
    return best >= 3 ? best * 3 : 0;
}

static bool is(const char *name, const char *what) {
    const size_t n = strlen(what);
    return !strncmp(name, what, n) && (name[n] == '.' || !name[n]);
}

void dsk_dir(const dsk_t *d, const char *title, dsk_dir_t *out) {
    memset(out, 0, sizeof *out);
    dsk_sector_t s;
    // the format by its sectors' numbers: data ($C1), system ($41, the
    // directory after two tracks), IBM ($01, after one)
    int lowest = 256;
    for (int i = 0; dsk_sector(d, 0, 0, i, &s); i++)
        if (s.r < lowest) lowest = s.r;
    int first, track0, spt = 9;
    if ((lowest & 0xC0) == 0xC0) first = 0xC1, track0 = 0;
    else if ((lowest & 0xC0) == 0x40) first = 0x41, track0 = 2;
    else first = 1, track0 = 1, spt = 8;
    if (first == 0x41 && by_id(d, 0, 0x41, &s)) {               // a boot sector with something in it
        const uint8_t *b = d->data + s.at;
        int other = 0;
        for (int i = 1; i < 256; i++) other += b[i] != b[0];
        out->boot = other > 16;
    }
    for (int e = 0; e < 64; e++) {
        const uint8_t *p = block(d, first, track0, spt, e / 32, e / 16 % 2);
        if (!p) break;
        p += e % 16 * 32;
        if (p[0] > 15) continue;
        bool ok = true;
        for (int i = 1; i < 12; i++)
            if ((p[i] & 127) < 32) ok = false;
        if (!ok || (p[1] & 127) == ' ') continue;
        char name[13];
        int n = 0;
        for (int i = 1; i < 9; i++)
            if ((p[i] & 127) != ' ') name[n++] = (char)(p[i] & 127);
        if ((p[9] & 127) != ' ') {
            name[n++] = '.';
            for (int i = 9; i < 12; i++)
                if ((p[i] & 127) != ' ') name[n++] = (char)(p[i] & 127);
        }
        name[n] = 0;
        dsk_file_t *f = NULL;
        for (int i = 0; i < out->n; i++)
            if (!strcmp(out->f[i].name, name) && out->f[i].user == p[0]) f = &out->f[i];
        if (!f) {
            if (out->n == DSK_FILES) break;
            f = &out->f[out->n++];
            memcpy(f->name, name, sizeof name);
            f->user = p[0];
            f->hidden = p[10] & 0x80;
        }
        f->bytes += p[15] * 128u;
        if (p[12] == 0 && p[16]) {                              // its start: an AMSDOS header?
            const uint8_t *h = block(d, first, track0, spt, p[16], 0);
            if (h) {
                uint32_t sum = 0;
                for (int i = 0; i < 67; i++) sum += h[i];
                f->header = sum && (sum & 0xFFFF) == rd16(h + 67);
                if (f->header) {
                    f->basic = (h[18] & 0x0E) == 0;
                    f->binary = (h[18] & 0x0E) == 2;
                    f->ascii = (h[18] & 0x0E) == 6;
                    f->load = (uint16_t)rd16(h + 21);
                    f->len = (uint16_t)rd16(h + 24);
                    f->exec = (uint16_t)rd16(h + 26);
                } else {                                        // text: a listing if it begins with a number
                    int i = 0;
                    while (i < 8 && h[i] == ' ') i++;
                    f->ascii = h[i] >= '0' && h[i] <= '9';
                }
            }
        }
    }
    // how likely each one starts the disk
    int basics = 0;
    for (int i = 0; i < out->n; i++) basics += out->f[i].basic && !out->f[i].user && !out->f[i].hidden;
    for (int i = 0; i < out->n; i++) {
        dsk_file_t *f = &out->f[i];
        const char *ext = strchr(f->name, '.');
        int v = 0;
        if (f->basic) v += 40 + (basics == 1 ? 25 : 0);
        else if (f->binary) v += f->exec ? 22 : -30;
        else if (f->ascii) v += 15;
        else v -= 60;
        if (!ext) v += 12;
        else if (is(ext, ".BAS")) v += 14;
        else if (is(ext, ".BIN")) v += 8;
        else if (is(ext, ".COM") || is(ext, ".BAK") || is(ext, ".SCR") || is(ext, ".PIC")) v -= 30;
        else v -= 8;
        static const char *const START[] = {"DISC", "DISK", "DISQUE", "DISCO"};
        for (int k = 0; k < 4; k++)
            if (is(f->name, START[k])) v += 45;
        static const char *const LIKELY[] = {"LOADER", "LOAD", "START", "MENU", "RUN", "GO", "BOOT", "GAME", "JEU", "AUTO", "INTRO", "CHARGEUR", "CARGADOR"};
        for (int k = 0; k < (int)(sizeof LIKELY / sizeof *LIKELY); k++)
            if (is(f->name, LIKELY[k])) v += 16;
        if (f->name[0] == '-' || f->name[0] == '!' || f->name[0] == '_') v += 12;
        v += likeness(f->name, title);
        if (f->hidden) v -= 25;
        if (f->user) v -= 60;
        f->score = (int16_t)v;
    }
    for (int i = 1; i < out->n; i++) {                          // the best first, the disk's order otherwise
        const dsk_file_t f = out->f[i];
        int k = i;
        for (; k > 0 && out->f[k - 1].score < f.score; k--) out->f[k] = out->f[k - 1];
        out->f[k] = f;
    }
    while (out->n && out->f[out->n - 1].score < -40) out->n--;
    if (out->n) out->sure = out->f[0].score > 0 && (out->n == 1 || out->f[0].score >= out->f[1].score + 10);
}

void dsk_command(const dsk_dir_t *dir, int i, char *out, int size) {
    int n = 0;
    out[0] = 0;
    if (dir->boot && i == 0 && (!dir->n || dir->f[0].score < 30)) {
        strncpy(out, "|CPM\n", (size_t)size);
        return;
    }
    if (i >= dir->n) {
        strncpy(out, "CAT\n", (size_t)size);
        return;
    }
    if (dir->f[i].user) {                                       // |USER,n first
        const char *u = "|USER,";
        while (*u) out[n++] = *u++;
        if (dir->f[i].user >= 10) out[n++] = '1';
        out[n++] = (char)('0' + dir->f[i].user % 10);
        out[n++] = '\n';
    }
    const char *r = "RUN\"";
    while (*r) out[n++] = *r++;
    for (const char *p = dir->f[i].name; *p; p++) out[n++] = *p;
    if (!strchr(dir->f[i].name, '.')) out[n++] = '.';           // (no type: or AMSDOS would try .BAS and .BIN)
    out[n++] = '\n';
    out[n] = 0;
}
