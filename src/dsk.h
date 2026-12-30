// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// dsk.h -- a disk image (.dsk, standard "MV - CPC" and "EXTENDED"), its
// tracks and sectors, its directory, and the command that starts what's on it.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define DSK_TRACKS 86
#define DSK_MAX    0x100000             // bytes an image can have here

typedef struct {
    uint8_t *data;                      // the image (in the PSRAM on the cart)
    uint32_t size;
    uint8_t tracks, sides;
    bool extended, wp;
    uint32_t at[DSK_TRACKS][2];         // each track's block, 0 for none
    uint8_t *dirty;                     // a bit for each 512 bytes changed, or NULL (DSK_MAX / 4096 bytes)
    uint32_t writes;                    // sectors written so far
} dsk_t;

typedef struct {
    uint8_t c, h, r, n, st1, st2;
    uint32_t at, len;                   // its bytes in the image
} dsk_sector_t;

bool dsk_open(dsk_t *d, uint8_t *data, uint32_t size);     // false: not a disk image
int dsk_sectors(const dsk_t *d, int track, int side);      // 0: no such track, or not formatted
bool dsk_sector(const dsk_t *d, int track, int side, int i, dsk_sector_t *s);
void dsk_touch(dsk_t *d, uint32_t at, uint32_t len);        // bytes changed: marked dirty

// ---- the directory -----------------------------------------------------------------------
#define DSK_FILES 64
typedef struct {
    char name[13];                      // NAME.EXT
    uint8_t user;
    bool hidden, header, basic, ascii, binary;
    uint16_t load, exec, len;           // from its AMSDOS header
    uint32_t bytes;                     // its records
    int16_t score;                      // how likely it starts the disk
} dsk_file_t;

typedef struct {
    dsk_file_t f[DSK_FILES];            // the best first
    int n;
    bool boot;                          // it starts with |CPM: a boot sector on track 0
    bool sure;                          // the first choice stands out
} dsk_dir_t;

// title: the image's file name, which a disk's starting file often resembles
void dsk_dir(const dsk_t *d, const char *title, dsk_dir_t *out);
// what to type to start choice i (the boot sector when it starts that way): RUN"NAME and RETURN
void dsk_command(const dsk_dir_t *dir, int i, char *out, int size);
