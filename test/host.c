// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// host.c -- the machine alone on a computer, as fast as it goes: for tests,
// comparing with MAME and looking at many games. See usage() below.
//
//   sh test/host.sh OUT          builds it
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpc.h"
#include "cpcsnd.h"
#include "cpcvid.h"
#include "fdc.h"
#include "tms9918_rgb.h"
#include "sna.h"
#include "typist.h"

static uint8_t ram[0x20000], rom[0x8000], ados[0x4000], bands[192][256];
static uint8_t *image;
static uint32_t pictures;

static void on_band(int r, const uint8_t *px) { memcpy(bands[r * 8], px, 2048); }
static uint8_t border;
static void on_done(uint8_t b) { border = b; pictures++; }

static uint8_t *load(const char *path, long *size) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "can't open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    rewind(f);
    uint8_t *p = malloc((size_t)*size + 1);
    if (fread(p, 1, (size_t)*size, f) != (size_t)*size) exit(2);
    fclose(f);
    return p;
}

static void shot_full(const char *path) {
    static const uint8_t L[3] = {0, 128, 255};
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", HOST_W, HOST_H);
    for (int y = 0; y < HOST_H; y++)
        for (int x = 0; x < HOST_W; x++) {
            const int c = cpcvid_host[y][x];
            const uint8_t o[3] = {L[c / 3 % 3], L[c / 9], L[c % 3]};
            fwrite(o, 1, 3, f);
        }
    fclose(f);
}
static void shot_tv(const char *path) {
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n256 192\n255\n");
    for (int y = 0; y < 192; y++)
        for (int x = 0; x < 256; x++) fwrite(tms9918_rgb[bands[y][x] & 15], 1, 3, f);
    fclose(f);
}
// the text on the screen that's in the CPC's own letters, by the ROM's font
static void text_out(void) {
    const int px = cpc.mode == 1 ? 2 : cpc.mode == 2 ? 1 : 4, cols = 80 * cpc.cr[1] / 40 * 8 / (8 * px);
    const uint16_t base = (uint16_t)((cpc.cr[12] & 0x30) << 10), off = (uint16_t)((cpc.cr[12] << 9 | cpc.cr[13] << 1) & 0x7FF);
    printf("text ");
    for (int r = 0; r < 25; r++) {
        int spaces = 0, any = 0;
        for (int c = 0; c < cols && c < 80; c++) {
            uint8_t g[8];
            int pens[64], first = -1;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++) {
                    const int sx = (c * 8 + x) * px;            // in mode 2's pixels
                    const uint8_t b = cpc.ram[base | y << 11 | ((off + r * cpc.cr[1] * 2 + sx / 8) & 0x7FF)];
                    const int q = sx % 8;
                    int pen;
                    if (px == 1) pen = b >> (7 - q) & 1;
                    else if (px == 2) pen = (b >> (7 - q / 2) & 1) | (b >> (3 - q / 2) & 1) << 1;
                    else pen = q < 4 ? (b >> 7 & 1) | (b >> 3 & 1) << 1 | (b >> 5 & 1) << 2 | (b >> 1 & 1) << 3
                                     : (b >> 6 & 1) | (b >> 2 & 1) << 1 | (b >> 4 & 1) << 2 | (b & 1) << 3;
                    pens[y * 8 + x] = pen;
                }
            first = pens[7];
            int hit = 0;
            for (int y = 0; y < 8; y++) {
                g[y] = 0;
                for (int x = 0; x < 8; x++) g[y] = (uint8_t)(g[y] << 1 | (pens[y * 8 + x] != first));
            }
            for (int ch = 32; ch < 127; ch++)
                if (!memcmp(rom + 0x3800 + ch * 8, g, 8)) { hit = ch; break; }
            if (hit > 32) {
                if (spaces && any) putchar(' ');
                putchar(hit);
                spaces = 0;
                any = 1;
            } else spaces++;
        }
        if (any) putchar('/');
    }
    putchar('\n');
}
static uint32_t hash(const void *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}

static FILE *iof;
static double state_us;                // when MAME's state was
// -iocmp: MAME's OUTs beside ours, one by one: how many agree in order, and
// how often the time between them moved
static struct { float dt; uint16_t port; uint8_t v; } *mo;
static int mn, mi, slips;
static bool cmp_over;
static double first_off;
static void on_cmp(uint16_t port, uint8_t v) {
    if (cmp_over || mi >= mn) return;
    if (mo[mi].port != port || mo[mi].v != v) {
        cmp_over = true;
        return;
    }
    const double off = (double)cpc_now() - (double)mo[mi].dt;
    if (mi && (off - first_off > 0.5 || off - first_off < -0.5)) slips++;
    first_off = off;
    mi++;
}
static void on_out(uint16_t port, uint8_t v) { fprintf(iof, "%.2f %04X %02X\n", (double)cpc_now() + (state_us ? state_us - 100000 : 0), port, v); }

// A state of MAME's (the work folder's trace.lua), taken as an interrupt's
// first instruction is fetched: the CRTC's place is worked out from that,
// k interrupts after the vertical sync's.
#ifndef CPC_VS_HSYNCS
#define CPC_VS_HSYNCS 2
#endif
static void state_load(const char *path, int k, int j) {
    long n;
    uint8_t *p = load(path, &n), *q = p;
#define W(x) (x = (uint16_t)(q[0] | q[1] << 8), q += 2)
    uint16_t v[72];
    for (int i = 0; i < 70; i++) W(v[i]);
    uint16_t w[9];
    memcpy(w, p + 2 * 70, 18);
    q = p + 2 * 79;
    memcpy(&state_us, q, 8);
    q += 8;
    memcpy(ram, q, (size_t)n - 166 > sizeof ram ? sizeof ram : (size_t)n - 166);
    cpcz80_t *z = &cpc.z;
    z->af.w = v[0]; z->bc.w = v[1]; z->de.w = v[2]; z->hl.w = v[3]; z->ix.w = v[4]; z->iy.w = v[5]; z->sp.w = v[6]; z->pc.w = v[7];
    z->af2.w = v[8]; z->bc2.w = v[9]; z->de2.w = v[10]; z->hl2.w = v[11]; z->wz.w = v[12];
    z->i = (uint8_t)v[13]; z->r = (uint8_t)v[14]; z->r7 = v[14] & 128; z->im = (uint8_t)v[15];
    z->iff1 = z->iff2 = z->halt = 0;
    z->pc.w = 0x38;
    for (int i = 0; i < 17; i++) cpc.ink[i] = cpc_hw27[v[19 + i] & 31];
    for (int i = 0; i < 18; i++) cpc.cr[i] = (uint8_t)v[36 + i];
    for (int i = 0; i < 16; i++) {
        cpc.ay.regs[i] = (uint8_t)v[54 + i];
        if (i < 14 && i != 13) ay8910_write(&cpc.ay, 0, i, (uint8_t)v[54 + i]);
    }
    cpc.pen = (uint8_t)w[0]; cpc.cr_sel = (uint8_t)w[1]; cpc.rmr = (uint8_t)w[2]; cpc.mode = cpc.rmr & 3; cpc.rom_sel = (uint8_t)w[3]; cpc.ram_cfg = (uint8_t)w[4];
    cpc.pa = (uint8_t)w[5]; cpc.pc = (uint8_t)w[6]; cpc.pctl = (uint8_t)w[7]; cpc.ay.latch = (uint8_t)w[8] & 15; cpc.ay.active = 1;
    cpc_banks();
    // the line: k * 52 + 2 syncs after the vertical sync's line began
    const int rl = cpc.cr[9] + 1, rows = cpc.cr[4] + 1;
    int line = cpc.cr[7] * rl + CPC_VS_HSYNCS - 1 + k * 52, row = line / rl;
    if (cpc.cr[7] * rl + CPC_VS_HSYNCS - 1 + k * 52 >= rows * rl + cpc.cr[5]) line -= rows * rl + cpc.cr[5], row = line / rl;
    cpc.vcc = (uint8_t)row;
    cpc.vlc = (uint8_t)(line % rl);
    cpc.vde = cpc.vcc < cpc.cr[6];
    cpc.vs_done = cpc.vcc == cpc.cr[7];
    cpc.vs = k == 0 ? (uint8_t)((cpc.cr[3] >> 4 ? cpc.cr[3] >> 4 : 16) - (CPC_VS_HSYNCS - 1)) : 0;
    cpc.ma_row = (uint16_t)(((cpc.cr[12] << 8 | cpc.cr[13]) + (cpc.vde ? cpc.vcc * cpc.cr[1] : 0)) & 0x3FFF);
    cpc.gac = 0;
    cpc.vs_wait = 0;
    cpc.t = 100000;
    cpc.ay.tick = cpc.t >> 3;
    cpc_events();
    cpc.line_t = cpc.t - 4 - (uint64_t)j - cpc.hs_at - (cpc.cr[3] & 15);
    cpc.hs_t = cpc.line_t + cpc.hs_at;
    cpc.phase = 1;
    cpc.int_at = ~(uint64_t)0;
    cpcz80_set_irq(z, 0);
}

#ifdef CPCZ80_TRACE                      // (a work build: every instruction, with its time)
FILE *ztf;
double zt_now(void);
double zt_now(void) { return (double)cpc_now() + (state_us ? state_us - 100000 : 0); }
#endif

static void usage(void) {
    fprintf(stderr, "host -roms DIR [-6128] [-dsk FILE] [-b FILE] [-type TEXT] [-auto] [-title NAME] [-list]\n"
                    "     [-key NAME:FROM:TO]... [-frames N] [-shot N]... [-every N] [-out PREFIX] [-wav FILE]\n"
                    "     [-ramdump N] [-close] [-pan X,Y] [-log] [-text] [-iolog FILE] [-sna FILE]\n");
    exit(2);
}

static int key_named(const char *n) {
    static const struct { const char *n; int k; } T[] = {
        {"up", K_JUP}, {"down", K_JDOWN}, {"left", K_JLEFT}, {"right", K_JRIGHT}, {"fire", K_JFIRE}, {"fire2", K_JFIREB},
        {"space", K_SPACE}, {"enter", K_RETURN}, {"cup", K_UP}, {"cdown", K_DOWN}, {"cleft", K_LEFT}, {"cright", K_RIGHT},
        {"copy", K_COPY}, {"esc", K_ESC}, {"ctrl", K_CTRL}, {"shift", K_SHIFT}, {"tab", K_TAB}, {"f1", K_F1}, {"f0", K_F0}};
    for (unsigned i = 0; i < sizeof T / sizeof *T; i++)
        if (!strcmp(T[i].n, n)) return T[i].k;
    bool sh;
    return strlen(n) == 1 ? cpc_char_key(n[0], &sh) : -1;
}

int main(int argc, char **argv) {
    const char *roms = NULL, *dsk = NULL, *dskb = NULL, *type = NULL, *out = "shot", *title = "", *wav = NULL;
    const char *state = NULL, *keyfile = NULL, *iocmp = NULL;
    const char *snaf = NULL;
    int sk = 0, sj = 0;
    bool m6128 = false, autorun = false, list = false, log = false, text = false;
    int frames = 500, every = 0, ramdump = -1, nkey = 0, nshot = 0;
    static struct { int k, from, to; } keys[256];
    static int shots[256];
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *b = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-6128")) m6128 = true;
        else if (!strcmp(a, "-auto")) autorun = true;
        else if (!strcmp(a, "-list")) list = true;
        else if (!strcmp(a, "-log")) log = true;
        else if (!strcmp(a, "-text")) text = true;
        else if (!strcmp(a, "-close")) cpcvid.view = VIEW_CLOSE;
        else if (!b) usage();
        else {
            i++;
            if (!strcmp(a, "-roms")) roms = b;
            else if (!strcmp(a, "-dsk")) dsk = b;
            else if (!strcmp(a, "-b")) dskb = b;
            else if (!strcmp(a, "-type")) type = b;
            else if (!strcmp(a, "-title")) title = b;
            else if (!strcmp(a, "-out")) out = b;
            else if (!strcmp(a, "-wav")) wav = b;
#ifdef CPCZ80_TRACE
            else if (!strcmp(a, "-ztrace")) ztf = fopen(b, "w");
#endif
            else if (!strcmp(a, "-state")) state = b;
            else if (!strcmp(a, "-keyfile")) keyfile = b;
            else if (!strcmp(a, "-sna")) snaf = b;
            else if (!strcmp(a, "-phase")) sscanf(b, "%d,%d", &sk, &sj);
            else if (!strcmp(a, "-iocmp")) iocmp = b;
            else if (!strcmp(a, "-iolog")) iof = fopen(b, "w");
            else if (!strcmp(a, "-frames")) frames = atoi(b);
            else if (!strcmp(a, "-every")) every = atoi(b);
            else if (!strcmp(a, "-ramdump")) ramdump = atoi(b);
            else if (!strcmp(a, "-shot") && nshot < 256) shots[nshot++] = atoi(b);
            else if (!strcmp(a, "-pan")) {
                int x = 0, y = 0;
                sscanf(b, "%d,%d", &x, &y);
                cpcvid.pan_x = (int16_t)x;
                cpcvid.pan_y = (int16_t)y;
            } else if (!strcmp(a, "-key") && nkey < 256) {
                char n[16];
                if (sscanf(b, "%15[^:]:%d:%d", n, &keys[nkey].from, &keys[nkey].to) != 3) usage();
                keys[nkey++].k = key_named(n);
            } else usage();
        }
    }
    if (!roms) usage();
    char path[1024];
    long n;
    snprintf(path, sizeof path, "%s/%s", roms, m6128 ? "cpc6128.rom" : "cpc464.rom");
    uint8_t *p = load(path, &n);
    memcpy(rom, p, 0x8000);
    snprintf(path, sizeof path, "%s/amsdos.rom", roms);
    memcpy(ados, load(path, &n), 0x4000);
    cpcvid_init();
    cpcvid.want = true;
    cpcvid.band = on_band;
    cpcvid.done = on_done;
    cpc_init(m6128, ram, rom, rom + 0x4000, ados);
    cpcsnd_init(59900, 100);
    cpcvid_host_on = true;
    static uint8_t dirty[2][DSK_MAX / 4096];
    dsk_dir_t dir = {0};
    if (dsk) {
        image = load(dsk, &n);
        fdc_disk[0].dirty = dirty[0];
        if (!dsk_open(&fdc_disk[0], image, (uint32_t)n)) { printf("not a disk image\n"); return 3; }
        dsk_dir(&fdc_disk[0], title, &dir);
        if (list) {
            printf("boot %d sure %d\n", dir.boot, dir.sure);
            for (int i = 0; i < dir.n; i++)
                printf("%-13s u%-2d %5u %s %s load %04X exec %04X score %d\n", dir.f[i].name, dir.f[i].user, dir.f[i].bytes,
                       dir.f[i].hidden ? "hid" : "   ", dir.f[i].basic ? "basic" : dir.f[i].binary ? "bin  " : dir.f[i].ascii ? "ascii" : "?    ",
                       dir.f[i].load, dir.f[i].exec, dir.f[i].score);
            if (!type && !autorun) return 0;
        }
    }
    if (dskb) {
        uint8_t *im = load(dskb, &n);
        fdc_disk[1].dirty = dirty[1];
        dsk_open(&fdc_disk[1], im, (uint32_t)n);
    }
    char cmd[64] = "";
    if (type) {
        char *o = cmd;
        for (const char *q = type; *q && o < cmd + 60; q++) {
            if (q[0] == '\\' && q[1] == 'n') *o++ = '\n', q++;
            else *o++ = *q;
        }
    } else if (autorun) dsk_command(&dir, 0, cmd, sizeof cmd);
    if (cmd[0]) typist_start(cmd, 50);
    if (iof) cpc_host_out = on_out;
    if (iocmp) {
        FILE *f = fopen(iocmp, "r");
        mo = malloc(sizeof *mo * 4000000);
        double t, t1 = 0;
        unsigned pt, v;
        while (f && mn < 4000000 && fscanf(f, "%lf %x %x", &t, &pt, &v) == 3) {
            if (!mn) t1 = t;
            mo[mn].dt = (float)(t - t1);
            mo[mn].port = (uint16_t)pt;
            mo[mn++].v = (uint8_t)v;
        }
        cpc_host_out = on_cmp;
        cpcvid_host_on = false;
    }
    FILE *wf = wav ? fopen(wav, "wb") : NULL;
    uint32_t wn = 0;
    if (wf) fseek(wf, 44, SEEK_SET);
    uint32_t last_hash = 0, changes = 0, was_pc = 0;
    (void)was_pc;
    if (snaf) {
        long n;
        uint8_t *d = load(snaf, &n);
        bool m = m6128;
        if (!sna_ok(d, (uint32_t)n, &m) || m != m6128) { printf("not a snapshot for this machine\n"); return 3; }
        sna_load(d, (uint32_t)n);
    }
    if (state) state_load(state, sk, sj);
    const uint64_t t0 = cpc.t;
    static struct { double t; int k, d; } kt[8192];     // MAME's keys, by time
    int nk = 0, kn = 0;
    if (keyfile) {
        FILE *f = fopen(keyfile, "r");
        while (f && nk < 8192 && fscanf(f, "%lf %d %d", &kt[nk].t, &kt[nk].k, &kt[nk].d) == 3) nk++;
        if (f) fclose(f);
        while (kn < nk && kt[kn].t < state_us) cpc_key(kt[kn].k, kt[kn].d), kn++;
    }
    for (int fr = 0; fr < frames && !cmp_over; fr++) {
        typist_frame();
        for (int k = 0; k < nkey; k++) {
            if (fr == keys[k].from) cpc_key(keys[k].k, true);
            if (fr == keys[k].to) cpc_key(keys[k].k, false);
        }
        const uint64_t to = t0 + (uint64_t)(fr + 1) * 19968;
        while (kn < nk && kt[kn].t - state_us + (double)t0 < (double)to) {
            const double t = kt[kn].t - state_us + (double)t0;
            if (t > (double)cpc.t) cpc_run_to((uint64_t)t);
            cpc_key(kt[kn].k, kt[kn].d);
            kn++;
        }
        cpc_run_to(to);
        cpcsnd_run();
        cpcsnd_frame();
        int16_t s[256];
        const int have = cpcsnd_waiting();
        cpcsnd_take(s, have > 256 ? 256 : have);
        if (wf) fwrite(s, 2, (size_t)have, wf), wn += (uint32_t)have;
        const uint32_t h = hash(cpcvid_host, sizeof cpcvid_host);
        if (h != last_hash) changes++;
        last_hash = h;
        bool take = every && fr % every == every - 1;
        for (int k = 0; k < nshot; k++) take |= shots[k] == fr;
        if (take) {
            snprintf(path, sizeof path, "%s-%05d.ppm", out, fr);
            shot_full(path);
            snprintf(path, sizeof path, "%s-%05d-tv.ppm", out, fr);
            shot_tv(path);
        }
        if (fr == ramdump) {
            snprintf(path, sizeof path, "%s-%05d.ram", out, fr);
            FILE *f = fopen(path, "wb");
            fwrite(ram, 1, m6128 ? 0x20000 : 0x10000, f);
            fclose(f);
        }
        if (log && fr % 50 == 49)
            printf("fr %d pc %04X sp %04X mode %d r1 %d r2 %d r6 %d r7 %d r12 %02X%02X wide %d lines %d changes %u reads %u idle %u digi %d\n", fr, cpc.z.pc.w,
                   cpc.z.sp.w, cpc.mode, cpc.cr[1], cpc.cr[2], cpc.cr[6], cpc.cr[7], cpc.cr[12], cpc.cr[13], cpcvid.wide, cpcvid.lines, changes, fdc_reads, cpc.z.idle_cycles, cpcsnd_busy());
    }
    if (wf) {
        const uint32_t rate = 5976, d = wn * 2, h[11] = {0x46464952, d + 36, 0x45564157, 0x20746D66, 16, 0x00010001, rate, rate * 2, 0x00100002, 0x61746164, d};
        rewind(wf);
        fwrite(h, 4, 11, wf);
        fclose(wf);
    }
    if (iocmp) printf("cmp %d %d %d\n", mi, slips, mn);
    if (text) text_out();
    printf("end pc %04X sp %04X iff %d halt %d changes %u reads %u writes %u pictures %u ram %08X cmd %s\n", cpc.z.pc.w, cpc.z.sp.w, cpc.z.iff1, cpc.z.halt,
           changes, fdc_reads, fdc_disk[0].writes, pictures, hash(ram, 0x10000), cmd[0] ? strtok(cmd, "\n") : "-");
    return 0;
}
