// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// store.c -- see store.h.
#include "store.h"

#include <stdio.h>
#include <string.h>
#ifdef _MSC_VER                            // (the simulator on Windows)
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
#else
#include <strings.h>
#endif

#include "pico/stdlib.h"

#include "cpcvid.h"
#include "cvframes.h"
#include "cvpsram.h"
#include "cvsd.h"
#include "fdc.h"
#include "swzip.h"

// ---- the PSRAM -----------------------------------------------------------------------------
#define AT_DISK(d) (CVPSRAM_CACHED + (uint32_t)(d) * DSK_MAX)
#define AT_FILE    (CVPSRAM_CACHED + 2 * DSK_MAX)               // a file as it's read
#define AT_ROMS    (CVPSRAM_CACHED + 3 * DSK_MAX)               // 16K each: BASIC, AMSDOS
#define FILE_MAX   DSK_MAX

static fs_t fs;                         // (one, 14K: the card has one file open at a time)
static uint8_t sec[512];
static bool ready;
static const char *why = "";

const char *store_error(void) { return why; }

bool store_start(void) {
    why = "NO CARD";
    if (!cvsd_card_in()) return false;
    if (!cvsd_resume() && !cvsd_init()) {
        why = "THE CARD DIDN'T START";
        return false;
    }
    if (fs_mount(&fs, cvsd_read) != FS_OK) {
        why = "THE CARD ISN'T FAT OR EXFAT";
        return false;
    }
    fs_set_writer(&fs, cvsd_write);
    ready = true;
    why = "";
    return true;
}

// a whole file into AT_FILE: its size, or 0
static int open_sav = -1;               // the drive whose .sav is fs's open file

static uint32_t read_file(const fs_file_t *f) {
    if (f->is_dir || !f->size || f->size > FILE_MAX) return 0;
    open_sav = -1;                      // (fs has one open file: a save after this opens its .sav again)
    if (fs_open(&fs, f) != FS_OK) return 0;
    const uint32_t n = (uint32_t)f->size;
    for (uint32_t k = 0; k * 512 < n; k++) {
        if (k % 32 == 0) cvf_task(time_us_32());
        const uint32_t lba = fs_lba(&fs, k);
        if (!lba || !cvsd_read(lba, AT_FILE + k * 512)) return 0;
    }
    return n;
}

// ---- the ROMs ------------------------------------------------------------------------------
static const char *const DIRS[] = {"/BIOS/", "/BIOS/Amstrad CPC/", "/BIOS/Amstrad/", "/BIOS/Amstrad/CPC/", "/BIOS/CPC/", HOME "/"};

// the first of names[] there is, with a size that fits, read into AT_FILE
static uint32_t find_rom(const char *const *names, uint32_t size) {
    char path[64];
    for (unsigned d = 0; d < sizeof DIRS / sizeof *DIRS; d++)
        for (int i = 0; names[i]; i++) {
            fs_file_t f;
            cvf_task(time_us_32());
            snprintf(path, sizeof path, "%s%s", DIRS[d], names[i]);
            if (fs_find(&fs, path, &f) != FS_OK) continue;
            if (size && f.size != size && f.size != size + 128) continue;   // (with an AMSDOS header, some have 128 bytes more)
            const uint32_t n = read_file(&f);
            if (!n) continue;
            if (size && n == size + 128) memmove(AT_FILE, AT_FILE + 128, size);
            return n;
        }
    return 0;
}

bool store_roms(bool m6128, uint8_t *os, store_roms_t *r) {
    static const char *const BOTH4[] = {"cpc464.rom", "464.rom", "CPC464.BIN", NULL};
    static const char *const BOTH6[] = {"cpc6128.rom", "6128.rom", "CPC6128.BIN", NULL};
    static const char *const OS4[] = {"os464.rom", "OS_464.ROM", "464_OS.ROM", NULL};
    static const char *const OS6[] = {"os6128.rom", "OS_6128.ROM", "6128_OS.ROM", NULL};
    static const char *const BA4[] = {"basic464.rom", "BASIC_464.ROM", "BASIC_1.0.ROM", "basic1-0.rom", NULL};
    static const char *const BA6[] = {"basic6128.rom", "BASIC_6128.ROM", "BASIC_1.1.ROM", "basic1-1.rom", NULL};
    static const char *const DOS[] = {"amsdos.rom", "cpcados.rom", "cpc_amsdos.rom", "AMSDOS_0.5.ROM", "amsdos_7.rom", NULL};
    static const char *const ZIP4[] = {"cpc464.zip", NULL};
    static const char *const ZIP6[] = {"cpc6128.zip", NULL};
    static const char *const ZIPD[] = {"cpc_ddi1.zip", "cpc6128.zip", NULL};
    memset(r, 0, sizeof *r);
    uint8_t *const basic = AT_ROMS, *const dos = AT_ROMS + 0x4000;
    r->basic_at = basic;
    r->dos_at = dos;
    if (!ready) return false;
    if (find_rom(m6128 ? BOTH6 : BOTH4, 0x8000)) {
        memcpy(os, AT_FILE, 0x4000);
        memcpy(basic, AT_FILE + 0x4000, 0x4000);
        r->os = r->basic = true;
    }
    if (!r->os && find_rom(m6128 ? OS6 : OS4, 0x4000)) {
        memcpy(os, AT_FILE, 0x4000);
        r->os = true;
    }
    if (!r->basic && find_rom(m6128 ? BA6 : BA4, 0x4000)) {
        memcpy(basic, AT_FILE, 0x4000);
        r->basic = true;
    }
    if (find_rom(DOS, 0x4000)) {
        memcpy(dos, AT_FILE, 0x4000);
        r->dos = true;
    }
    // MAME's sets: the machine's 32K, and the disk's 16K
    if (!r->os || !r->basic) {
        const uint32_t n = find_rom(m6128 ? ZIP6 : ZIP4, 0);
        swzip_entry_t e;
        for (int i = 0; n && swzip_entry(AT_FILE, n, i, &e); i++) {
            cvf_task(time_us_32());
            if (e.usize == 0x8000 && swzip_read(&e, AT_DISK(1))) {
                memcpy(os, AT_DISK(1), 0x4000);
                memcpy(basic, AT_DISK(1) + 0x4000, 0x4000);
                r->os = r->basic = true;
            }
        }
    }
    if (!r->dos) {
        const uint32_t n = find_rom(ZIPD, 0);
        swzip_entry_t e;
        for (int i = 0; n && swzip_entry(AT_FILE, n, i, &e); i++) {
            cvf_task(time_us_32());
            if (e.usize == 0x4000 && swzip_read(&e, dos)) r->dos = true;
        }
    }
    return r->os && r->basic && r->dos;
}

// ---- what a game writes: NAME.sav -------------------------------------------------------------
// The first sector: who it is, the image's size and check, then (the second)
// a bit for each 512 bytes that changed, then the image's sectors in their
// places, those that changed.
#define SAV_MAGIC "CPCDSK_1"
typedef struct {
    char magic[8];
    uint32_t size, sum;
} sav_head_t;
static struct {
    int set;                            // which of the set is in the drive, or -1
    uint32_t sum;                       // of the image as it came
    uint8_t dirty[DSK_MAX / 4096];      // to be written
    uint8_t kept[DSK_MAX / 4096];       // in the file
    uint32_t writes_seen, rest_us;      // when it last changed
    bool changed, failed;
    uint32_t at;                        // the next sector to look at
} dr[2] = {{.set = -1}, {.set = -1}};

static uint32_t check(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i += 61) h = (h ^ p[i]) * 16777619u;
    return h;
}

char store_folder[256], store_name[256];
store_disk_t store_set[STORE_SET];
int store_nset;
const uint8_t *store_sna;
uint32_t store_sna_size;

// the .sav's name for a disk of the set
static int sav_name(const store_disk_t *d, uint16_t *name) {
    int n = d->clus ? fs_name16(&fs, store_folder[0] ? store_folder : "/", d->clus, name, FS_LNAME - 5) : -1;
    if (n <= 0)
        for (n = 0; d->name[n]; n++) name[n] = (uint8_t)d->name[n];
    int stem = n;
    for (int i = n - 1; i > 0; i--)
        if (name[i] == '.') {
            stem = i;
            break;
        }
    static const char E[] = ".sav";
    for (int i = 0; i < 4; i++) name[stem + i] = (uint8_t)E[i];
    return stem + 4;
}

static bool sav_find(int d, bool make) {
    static uint16_t name[FS_LNAME];
    if (open_sav == d) return true;
    if (dr[d].set < 0) return false;
    const int n = sav_name(&store_set[dr[d].set], name);
    fs_file_t f;
    bool made = false;
    const uint32_t size = 1024 + ((fdc_disk[d].size + 511) & ~511u);
    if (fs_create(&fs, store_folder[0] ? store_folder : "/", name, n, make ? size : 0, &f, &made) != FS_OK) return false;
    open_sav = -1;
    if (f.size != size || fs_open(&fs, &f) != FS_OK) return false;
    if (made) {                         // its first sectors before anything counts on them
        memset(sec, 0, sizeof sec);
        if (fs_write_sec(&fs, 0, sec) != FS_OK || fs_write_sec(&fs, 1, sec) != FS_OK) return false;
    }
    open_sav = d;
    return true;
}

static void sav_load(int d) {
    memset(dr[d].dirty, 0, sizeof dr[d].dirty);
    memset(dr[d].kept, 0, sizeof dr[d].kept);
    dr[d].changed = dr[d].failed = false;
    dr[d].writes_seen = 0;
    dr[d].at = 0;
    if (!sav_find(d, false)) return;
    sav_head_t h;
    if (!cvsd_read(fs_lba(&fs, 0), sec)) return;
    memcpy(&h, sec, sizeof h);
    if (memcmp(h.magic, SAV_MAGIC, 8) || h.size != fdc_disk[d].size || h.sum != dr[d].sum) return;
    if (!cvsd_read(fs_lba(&fs, 1), sec)) return;
    memcpy(dr[d].kept, sec, sizeof dr[d].kept);
    for (uint32_t k = 0; k * 512 < fdc_disk[d].size; k++) {
        if (!(dr[d].kept[k >> 3] >> (k & 7) & 1)) continue;
        cvf_task(time_us_32());
        const uint32_t left = fdc_disk[d].size - k * 512;
        if (cvsd_read(fs_lba(&fs, 2 + k), sec)) memcpy(fdc_disk[d].data + k * 512, sec, left < 512 ? left : 512);
    }
}

bool store_unsaved(void) { return dr[0].changed || dr[1].changed; }

// one sector of what changed, then the map: false when there's nothing left
static bool sav_write(int d) {
    if (!dr[d].changed || dr[d].failed) return false;
    if (!sav_find(d, true)) {
        dr[d].failed = true;
        why = "THE DISK'S CHANGES DIDN'T SAVE";
        return false;
    }
    const uint32_t n = (fdc_disk[d].size + 511) / 512;
    for (uint32_t k = dr[d].at; k < n; k++) {
        if (!(dr[d].dirty[k >> 3] >> (k & 7) & 1)) continue;
        const uint32_t left = fdc_disk[d].size - k * 512;
        memset(sec, 0, sizeof sec);
        memcpy(sec, fdc_disk[d].data + k * 512, left < 512 ? left : 512);
        dr[d].dirty[k >> 3] &= (uint8_t)~(1 << (k & 7));
        dr[d].kept[k >> 3] |= (uint8_t)(1 << (k & 7));
        if (fs_write_sec(&fs, 2 + k, sec) != FS_OK) dr[d].failed = true;
        dr[d].at = k + 1;
        return true;
    }
    memset(sec, 0, sizeof sec);
    memcpy(sec, dr[d].kept, sizeof dr[d].kept);
    bool ok = fs_write_sec(&fs, 1, sec) == FS_OK;
    sav_head_t h = {.size = fdc_disk[d].size, .sum = dr[d].sum};
    memcpy(h.magic, SAV_MAGIC, 8);
    memset(sec, 0, sizeof sec);
    memcpy(sec, &h, sizeof h);
    ok = ok && fs_write_sec(&fs, 0, sec) == FS_OK;
    dr[d].at = 0;
    dr[d].changed = false;
    if (!ok) dr[d].failed = true;
    return false;
}

void store_step(uint32_t now) {
    if (!ready) return;
    for (int d = 0; d < 2; d++) {
        if (fdc_disk[d].writes != dr[d].writes_seen) {
            dr[d].writes_seen = fdc_disk[d].writes;
            dr[d].changed = true;
            dr[d].rest_us = now;
            dr[d].at = 0;
        }
        if (dr[d].changed && now - dr[d].rest_us > 1500000u && !dr[d].failed) {
            sav_write(d);
            return;
        }
    }
}

void store_flush(void) {
    for (int d = 0; d < 2; d++) {
        if (fdc_disk[d].writes != dr[d].writes_seen) dr[d].changed = true, dr[d].at = 0;
        dr[d].writes_seen = fdc_disk[d].writes;
        while (sav_write(d)) {}
    }
    store_opts_save();
}

// ---- disks ---------------------------------------------------------------------------------
static bool ends(const char *s, const char *e) {
    const size_t n = strlen(s), m = strlen(e);
    if (n < m) return false;
    for (size_t i = 0; i < m; i++)
        if ((s[n - m + i] | 0x20) != (e[i] | 0x20)) return false;
    return true;
}

// AT_FILE's n bytes into `to`, taken out of a zip if they are one
static uint32_t unpack(uint8_t *to, uint32_t n) {
    if (n > 4 && AT_FILE[0] == 'P' && AT_FILE[1] == 'K') {
        swzip_entry_t e;
        for (int i = 0; swzip_entry(AT_FILE, n, i, &e); i++) {
            if (!e.data || e.usize < 256 || e.usize > DSK_MAX) continue;
            cvf_task(time_us_32());
            if (!swzip_read(&e, to)) continue;
            if (!memcmp(to, "MV - ", 5) || !memcmp(to, "EXTENDED", 8) || !memcmp(to, "MV - SNA", 8)) return e.usize;
        }
        why = "NO DISK IN THE ZIP";
        return 0;
    }
    memcpy(to, AT_FILE, n);
    return n;
}

static bool load(int d, const fs_file_t *f, int set) {
    open_sav = -1;
    fdc_disk[d].data = NULL;
    dr[d].set = -1;
    uint32_t n = read_file(f);
    if (!n) {
        why = f->size > FILE_MAX ? "THE FILE IS TOO BIG" : "THE FILE DIDN'T READ";
        return false;
    }
    n = unpack(AT_DISK(d), n);
    if (!n) return false;
    if (d == 0 && !memcmp(AT_DISK(0), "MV - SNA", 8)) {
        store_sna = AT_DISK(0);
        store_sna_size = n;
        return true;
    }
    if (!dsk_open(&fdc_disk[d], AT_DISK(d), n)) {
        why = "NOT A CPC DISK";
        return false;
    }
    fdc_disk[d].dirty = dr[d].dirty;
    dr[d].set = set;
    dr[d].sum = check(AT_DISK(d), n);
    sav_load(d);
    return true;
}

bool store_open(void) {
    const cvl_t *b = cvf_launch();
    if (!b || !b->path[0]) return false;
    const char *slash = strrchr(b->path, '/');
    snprintf(store_folder, sizeof store_folder, "%.*s", slash ? (int)(slash - b->path) : 0, b->path);
    snprintf(store_name, sizeof store_name, "%s", slash ? slash + 1 : b->path);
    fs_file_t f;
    cvsd_launched_file(b, &f);
    store_disk_t *s = &store_set[0];
    snprintf(s->name, sizeof s->name, "%.63s", store_name);
    s->clus = f.first_clus;
    s->size = (uint32_t)f.size;
    s->contig = f.contig;
    store_nset = 1;
    return load(0, &f, 0);
}

int store_in(int d) { return dr[d].set; }

bool store_insert(int d, int i) {
    if (i < 0 || i >= store_nset) return false;
    // what the disk in the drive has unsaved first
    if (fdc_disk[d].writes != dr[d].writes_seen) dr[d].changed = true, dr[d].at = 0;
    while (sav_write(d)) {}
    if (dr[!d].set == i) {                                      // it's in the other drive: out of it
        store_flush();
        fdc_disk[!d].data = NULL;
        dr[!d].set = -1;
    }
    fs_file_t f = {0};
    snprintf(f.name, sizeof f.name, "%.63s", store_set[i].name);
    f.first_clus = store_set[i].clus;
    f.size = store_set[i].size;
    f.contig = store_set[i].contig;
    return load(d, &f, i);
}

// the length of a name up to its "(Disk" or "(Side" (0: it has none)
static int stem_len(const char *s) {
    for (int i = 0; s[i]; i++)
        if (s[i] == '(' && (!strncasecmp(s + i, "(Dis", 4) || !strncasecmp(s + i, "(Side", 5) || !strncasecmp(s + i, "(Face", 5))) return i;
    return 0;
}

bool store_scan(void) {
    static fs_dir_t dir;
    static int state;                   // 0 not begun, 1 going, 2 done
    static int stem;
    if (state == 2) return true;
    if (!ready || !store_nset) {
        state = 2;
        return true;
    }
    if (!state) {
        stem = stem_len(store_name);
        state = stem && fs_dir_open_path(&fs, &dir, store_folder[0] ? store_folder : "/") == FS_OK ? 1 : 2;
        return state == 2;
    }
    for (int k = 0; k < 4; k++) {
        fs_file_t f;
        if (fs_dir_next(&fs, &dir, &f) != 1) {
            state = 2;
            // in the order of their names
            for (int i = 2; i < store_nset; i++)
                for (int j = i; j > 1 && strcasecmp(store_set[j].name, store_set[j - 1].name) < 0; j--) {
                    const store_disk_t t = store_set[j];
                    store_set[j] = store_set[j - 1];
                    store_set[j - 1] = t;
                }
            return true;
        }
        if (f.is_dir || f.first_clus == store_set[0].clus || store_nset == STORE_SET) continue;
        if (strncasecmp(dir.lname, store_name, (size_t)stem) || !stem_len(dir.lname) || stem_len(dir.lname) != stem) continue;
        if (!ends(dir.lname, ".dsk") && !ends(dir.lname, ".zip")) continue;
        store_disk_t *s = &store_set[store_nset++];
        // (the end of a long name says which disk it is)
        const size_t n = strlen(dir.lname);
        snprintf(s->name, sizeof s->name, "%.63s", n > 63 ? dir.lname + n - 63 : dir.lname);
        s->clus = f.first_clus;
        s->size = (uint32_t)f.size;
        s->contig = f.contig;
    }
    return false;
}

// ---- settings --------------------------------------------------------------------------------
// One file for all games: 64 sectors of 16 entries, a game's sector by its
// name's hash. A full sector loses its oldest entry (they're kept newest first).
#define OPTS_SECTORS 64
_Static_assert(sizeof(store_opts_t) == 32, "a sector holds 16");
store_opts_t opts;
static store_opts_t opts_was;

static uint32_t name_hash(void) {
    uint32_t h = 2166136261u;
    const int n = stem_len(store_name);
    for (int i = 0; store_name[i] && (!n || i < n); i++) h = (h ^ (uint8_t)(store_name[i] | 0x20)) * 16777619u;
    return h ? h : 1;
}

static bool opts_open(bool make) {
    static const char NAME[] = "CPC settings.cfg";
    uint16_t name[24];
    int n = 0;
    for (; NAME[n]; n++) name[n] = (uint8_t)NAME[n];
    fs_file_t f;
    bool made = false;
    open_sav = -1;
    if (!ready) return false;
    int r = fs_create(&fs, HOME, name, n, make ? OPTS_SECTORS * 512 : 0, &f, &made);
    if (r != FS_OK && make) {           // no home folder yet
        static const char DIR[] = "Amstrad CPC";
        uint16_t d[16];
        int m = 0;
        for (; DIR[m]; m++) d[m] = (uint8_t)DIR[m];
        fs_file_t df;
        bool dm;
        if (fs_mkdir(&fs, "/", d, m, &df, &dm) != FS_OK) return false;
        r = fs_create(&fs, HOME, name, n, OPTS_SECTORS * 512, &f, &made);
    }
    if (r != FS_OK || f.size != OPTS_SECTORS * 512 || fs_open(&fs, &f) != FS_OK) return false;
    if (made) {
        memset(sec, 0, sizeof sec);
        for (uint32_t k = 0; k < OPTS_SECTORS; k++)
            if (fs_write_sec(&fs, k, sec) != FS_OK) return false;
    }
    return true;
}

void store_opts_load(void) {
    memset(&opts, 0, sizeof opts);
    opts.hash = name_hash();
    opts_was = opts;
    if (!opts_open(false) || !cvsd_read(fs_lba(&fs, opts.hash % OPTS_SECTORS), sec)) return;
    for (int i = 0; i < 16; i++) {
        store_opts_t o;
        memcpy(&o, sec + 32 * i, sizeof o);
        if (o.hash != opts.hash) continue;
        opts = opts_was = o;
        return;
    }
}

void store_opts_save(void) {
    if (!memcmp(&opts, &opts_was, sizeof opts) || !opts.hash) return;
    opts_was = opts;
    const uint32_t k = opts.hash % OPTS_SECTORS;
    if (!opts_open(true) || !cvsd_read(fs_lba(&fs, k), sec)) return;
    int at = 15;                        // where it was, or the oldest: the ones before it move down
    for (int i = 0; i < 16; i++) {
        uint32_t h;
        memcpy(&h, sec + 32 * i, 4);
        if (h == opts.hash || !h) {
            at = i;
            break;
        }
    }
    memmove(sec + 32, sec, (size_t)(32 * at));
    memcpy(sec, &opts, sizeof opts);
    fs_write_sec(&fs, k, sec);
}
