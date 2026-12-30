// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// store.h -- the card: the CPC's ROMs, the disk images (zipped or not), what
// games write on their disks, and each game's settings.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "dsk.h"

#define HOME "/Amstrad CPC"

bool store_start(void);                 // the card and its file system: false if there's none
const char *store_error(void);          // why the last thing didn't work (a line of the screen)

// ---- the ROMs ----------------------------------------------------------------------------
typedef struct {
    bool os, basic, dos;                // which were found
    const uint8_t *basic_at, *dos_at;   // 16K each
} store_roms_t;
// a machine's, the OS copied to os (16K): true when it has all three
bool store_roms(bool m6128, uint8_t *os, store_roms_t *r);

// ---- disks -------------------------------------------------------------------------------
#define STORE_SET 12
typedef struct {
    char name[64];
    uint32_t clus, size;
    bool contig;
} store_disk_t;
extern char store_folder[256], store_name[256];     // the game opened: where, and its name
extern store_disk_t store_set[STORE_SET];           // its disks (names alike up to "(Disk")
extern int store_nset;
extern const uint8_t *store_sna;                    // a snapshot was opened, not a disk
extern uint32_t store_sna_size;
bool store_open(void);                  // the file the menu opened: into drive A
bool store_scan(void);                  // looks for the game's other disks, some of the folder each call: true when done
bool store_insert(int drive, int i);    // disk i of the set
int store_in(int drive);                // which one is in it (-1: none, or not one of the set's)
// Writes: a disk that changed is kept in a file beside its image, NAME.sav,
// and the image itself is never written.
void store_step(uint32_t now_us);       // often: writes what changed, a sector at a time, once the disk has rested
void store_flush(void);                 // all of it now
bool store_unsaved(void);

// ---- settings, one for each game -----------------------------------------------------------
typedef struct {
    uint32_t hash;                      // of the game's name (0: an empty place)
    uint8_t machine;                    // 0 as the name says, 1 a 464, 2 a 6128
    uint8_t view;                       // VIEW_*
    uint8_t sound;                      // 0 samples, 1 the console's tones
    uint8_t stick;                      // STICK_*
    uint8_t key[10];                    // the CPC's key for each digit of the keypad + 1 (0: the digit's)
    uint8_t start;                      // the file it starts with + 1 (0: the best)
    uint8_t spare[9];
    uint16_t pan_x, pan_y;
} store_opts_t;                         // 32 bytes
extern store_opts_t opts;
void store_opts_load(void);             // for store_name
void store_opts_save(void);             // if they changed
