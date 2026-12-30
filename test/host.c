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
static uint32_t hash(const void *p, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}

static void usage(void) {
    fprintf(stderr, "host -roms DIR [-6128] [-dsk FILE] [-b FILE] [-type TEXT] [-auto] [-title NAME] [-list]\n"
                    "     [-key NAME:FROM:TO]... [-frames N] [-shot N]... [-every N] [-out PREFIX] [-wav FILE]\n"
                    "     [-ramdump N] [-close] [-pan X,Y] [-log]\n");
    exit(2);
}

static int key_named(const char *n) {
    static const struct { const char *n; int k; } T[] = {
        {"up", K_JUP}, {"down", K_JDOWN}, {"left", K_JLEFT}, {"right", K_JRIGHT}, {"fire", K_JFIRE1}, {"fire2", K_JFIRE2},
        {"space", K_SPACE}, {"enter", K_RETURN}, {"cup", K_UP}, {"cdown", K_DOWN}, {"cleft", K_LEFT}, {"cright", K_RIGHT},
        {"copy", K_COPY}, {"esc", K_ESC}, {"ctrl", K_CTRL}, {"shift", K_SHIFT}, {"tab", K_TAB}, {"f1", K_F1}, {"f0", K_F0}};
    for (unsigned i = 0; i < sizeof T / sizeof *T; i++)
        if (!strcmp(T[i].n, n)) return T[i].k;
    bool sh;
    return strlen(n) == 1 ? cpc_char_key(n[0], &sh) : -1;
}

int main(int argc, char **argv) {
    const char *roms = NULL, *dsk = NULL, *dskb = NULL, *type = NULL, *out = "shot", *title = "", *wav = NULL;
    bool m6128 = false, autorun = false, list = false, log = false;
    int frames = 500, every = 0, ramdump = -1, nkey = 0, nshot = 0;
    static struct { int k, from, to; } keys[256];
    static int shots[256];
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *b = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-6128")) m6128 = true;
        else if (!strcmp(a, "-auto")) autorun = true;
        else if (!strcmp(a, "-list")) list = true;
        else if (!strcmp(a, "-log")) log = true;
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
    FILE *wf = wav ? fopen(wav, "wb") : NULL;
    uint32_t wn = 0;
    if (wf) fseek(wf, 44, SEEK_SET);
    uint32_t last_hash = 0, changes = 0, was_pc = 0;
    (void)was_pc;
    for (int fr = 0; fr < frames; fr++) {
        typist_frame();
        for (int k = 0; k < nkey; k++) {
            if (fr == keys[k].from) cpc_key(keys[k].k, true);
            if (fr == keys[k].to) cpc_key(keys[k].k, false);
        }
        cpc_run_to((uint64_t)(fr + 1) * 19968);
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
    printf("end pc %04X sp %04X iff %d halt %d changes %u reads %u writes %u pictures %u ram %08X cmd %s\n", cpc.z.pc.w, cpc.z.sp.w, cpc.z.iff1, cpc.z.halt,
           changes, fdc_reads, fdc_disk[0].writes, pictures, hash(ram, 0x10000), cmd[0] ? strtok(cmd, "\n") : "-");
    return 0;
}
