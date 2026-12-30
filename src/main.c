// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// Amstrad CPC: plays Amstrad CPC 464 and 6128 games from disk images.
//
// Core 1 is the cartridge (the SDK's frame kernel). Core 0 is this file:
// for every list the console takes it runs the CPC for as long as a list
// lasts, makes the next list from the picture and the sound that came out,
// and between lists sees to the card and the USB port.
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"

#include "arcade/arcdac.h"
#include "arcade/arclist.h"
#include "cpc.h"
#include "cpcsnd.h"
#include "cpcvid.h"
#include "cvdiag.h"
#include "cvframes.h"
#include "cvinput.h"
#include "cvplayers.h"
#include "cvpsram.h"
#include "cvusb.h"
#include "fdc.h"
#include "handoff.h"
#include "nescv/nescv.h"
#include "pages.h"
#include "sna.h"
#include "store.h"
#include "typist.h"
// The console's program, 16K. The SDK keeps a copy of its own from
// cvf_start() on, so after that this one's place holds the CPC's OS ROM.
#define const
#include "gbkernel.h"
#undef const

// ---- the big things ------------------------------------------------------------------------
static nescv_t enc;                     // the console's picture
static uint8_t ram[0x20000];            // the CPC's
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
static uint8_t *const os_rom = gbkernel_bin;
_Static_assert(sizeof gbkernel_bin >= 0x4000, "the OS ROM's place");
#else
static uint8_t os_rom[0x4000];          // (the models' kernel is a small one)
#endif
static store_roms_t roms;
static dsk_dir_t dir;                   // the disk's files
static arc_dac_t dac;
static uint8_t list[CVF_LIST_MAX];

// ---- where we are ----------------------------------------------------------------------------
enum { AT_ERROR, AT_START, AT_RUN, AT_MENU, AT_MOVE };
static uint8_t at = AT_ERROR;
static bool keyboard, kb_top;           // the keyboard is on the screen, at its top
static bool m6128;
static int row, first;                  // the page's line, and the first one shown
static uint64_t pictures;
static uint32_t page_shown;             // the page version the console has

static void note(const char *s) { cvf_note(s); }

// ---- the picture -----------------------------------------------------------------------------
static const char KB_HELP[] = "FIRE PRESSES  # DONE  0-9 KEEPS";
static uint8_t held_keys[10];           // (the CPC's, for the keyboard's picture)

static CPC_HOT void on_band(int r, const uint8_t *px) {
    const int k = kb_top ? r : r - (24 - KB_ROWS);
    if (keyboard && k >= 0 && k < KB_ROWS) {
        static uint8_t b[8 * 256];
        kb_band(k, b, KB_HELP, held_keys);
        nescv_band(&enc, r, b, 256, NULL);
        return;
    }
    nescv_band(&enc, r, px, 256, NULL);
}

static CPC_HOT void on_done(uint8_t border) { nescv_band_done(&enc, ++pictures, border); }

static void page_draw(void) {
    if (page_shown == pg_version() || !nescv_wants_picture(&enc)) return;
    page_shown = pg_version();
    static uint8_t b[8 * 256];
    for (int r = 0; r < 24; r++) {
        pg_band(r, b);
        nescv_band(&enc, r, b, 256, NULL);
    }
    nescv_band_done(&enc, ++pictures, C_BLACK);
}

// ---- the machine -------------------------------------------------------------------------------
static bool wants_6128(void) {
    if (opts.machine) return opts.machine == 2;
    return !strstr(store_name, "464");
}

static uint64_t run_t;                  // how far the CPC should have got, in us << 16

static bool machine_start(int file) {
    m6128 = wants_6128();
    bool sna6128 = false;
    if (store_sna) {
        if (!sna_ok(store_sna, store_sna_size, &sna6128)) return false;
        m6128 = sna6128;
    }
    if (!store_roms(m6128, os_rom, &roms)) {
        store_roms_t other;             // only the other machine's: that one, then
        const store_roms_t these = roms;
        if (store_roms(!m6128, os_rom, &other)) {
            m6128 = !m6128;
            roms = other;
        } else {
            roms = these;
            return false;
        }
    }
    cpc_init(m6128, ram, os_rom, roms.basic_at, roms.dos_at);
    cpcsnd_reset();
    run_t = 0;
    if (store_sna) {
        sna_load(store_sna, store_sna_size);
        return true;
    }
    if (fdc_disk[0].data) {
        char cmd[48];
        dsk_command(&dir, file, cmd, sizeof cmd);
        typist_start(cmd, 60);
    }
    return true;
}

// ---- the controls ------------------------------------------------------------------------------
enum { STICK_JOY, STICK_CURSOR, STICK_QAOP, STICK_N };
static const char *const STICK_NAME[STICK_N] = {"JOYSTICK", "CURSOR KEYS + COPY", "Q A O P + SPACE"};
static const uint8_t STICK_KEYS[STICK_N][6] = {     // up right down left, the left fire, the right
    {K_JUP, K_JRIGHT, K_JDOWN, K_JLEFT, K_JFIRE, K_JFIREB},
    {K_UP, K_RIGHT, K_DOWN, K_LEFT, K_COPY, K_SPACE},
    {K_Q, K_P, K_A, K_O, K_SPACE, K_M},
};
static const uint8_t STICK2[6] = {K_J2UP, K_J2RIGHT, K_J2DOWN, K_J2LEFT, K_J2FIRE, K_J2FIREB};
static const uint8_t DIGIT[10] = {K_0, K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8, K_9};

static cvin_t in;
static cvplayers_t players;
static uint8_t pressed;                 // what went down this frame
static int keyed;
static uint8_t second;                  // player 2's CVIN_*
static uint32_t pad_was;
static bool shift_on, ctrl_on;          // the screen keyboard's
static uint32_t repeat;

// the USB keyboard: each key held, as the CPC's key and the shift it needs
static struct { uint8_t usage, key; int8_t shift; } usb[8];
static bool usb_shift, usb_ctrl;

static int usb_key(const cvkey_t *k, int8_t *shift) {
    static const struct { uint8_t usage, key; } T[] = {
        {0x28, K_RETURN}, {0x29, K_ESC}, {0x2A, K_DEL}, {0x2B, K_TAB}, {0x2C, K_SPACE}, {0x39, K_CAPS},
        {0x3A, K_F1}, {0x3B, K_F2}, {0x3C, K_F3}, {0x3D, K_F4}, {0x3E, K_F5}, {0x3F, K_F6}, {0x40, K_F7}, {0x41, K_F8}, {0x42, K_F9}, {0x43, K_F0},
        {0x49, K_COPY}, {0x4C, K_CLR}, {0x4D, K_COPY}, {0x4F, K_RIGHT}, {0x50, K_LEFT}, {0x51, K_DOWN}, {0x52, K_UP},
        {0x58, K_ENTER}, {0x59, K_F1}, {0x5A, K_F2}, {0x5B, K_F3}, {0x5C, K_F4}, {0x5D, K_F5}, {0x5E, K_F6}, {0x5F, K_F7}, {0x60, K_F8}, {0x61, K_F9},
        {0x62, K_F0}, {0x63, K_FDOT}};
    *shift = -1;
    for (unsigned i = 0; i < sizeof T / sizeof *T; i++)
        if (T[i].usage == k->usage) return T[i].key;
    bool sh;
    if (k->usage >= 0x04 && k->usage <= 0x1D) return cpc_char_key('a' + k->usage - 0x04, &sh);
    if (k->ascii > 32 && k->ascii < 127) {
        const int key = cpc_char_key(k->ascii, &sh);
        *shift = sh;
        return key;
    }
    return -1;
}

static bool menu_asked;
static void usb_in(const cvkey_t *k) {
    usb_shift = k->mods & CVKEY_SHIFT;
    usb_ctrl = k->mods & CVKEY_CTRL;
    if (k->usage == 0x45) {             // F12: the menu
        if (k->down) menu_asked = true;
        return;
    }
    for (int i = 0; i < 8; i++)
        if (usb[i].usage == k->usage) usb[i].usage = 0;
    if (!k->down) return;
    int8_t sh;
    const int key = usb_key(k, &sh);
    if (key < 0) return;
    for (int i = 0; i < 8; i++)
        if (!usb[i].usage) {
            usb[i].usage = k->usage;
            usb[i].key = (uint8_t)key;
            usb[i].shift = sh;
            return;
        }
}

static void controls(void) {
    uint8_t joy, fire, key;
    cvf_input(&joy, &fire, &key);
    cvin_frame(&in, joy, fire, key);
    in.pad = players.swap;
    cvin_update(&in);
    pressed = cvin_pressed(&in);
    keyed = cvin_key(&in);
    cvf_input2(&joy, &fire, &key);
    second = (uint8_t)((~joy & 15) | (fire & 1 ? 0 : CVIN_FIRE_L) | (fire & 2 ? 0 : CVIN_FIRE_R));
    uint32_t down = 0;
    for (int n = 0; n < 2; n++) {
        gamepad_t g;
        if (!cvusb_pad(n, &g)) continue;
        if (cvplayers_pad(&players, n, &g) == 1) {
            const uint32_t d = cvusb_pad_dirs(&g);
            second |= (uint8_t)((d & GP_UP ? CVIN_UP : 0) | (d & GP_RIGHT ? CVIN_RIGHT : 0) | (d & GP_DOWN ? CVIN_DOWN : 0) | (d & GP_LEFT ? CVIN_LEFT : 0) |
                                (g.buttons & GP_SOUTH ? CVIN_FIRE_L : 0) | (g.buttons & GP_EAST ? CVIN_FIRE_R : 0));
        } else {
            down = g.buttons;
            if (at == AT_RUN && opts.view == VIEW_CLOSE) {      // the right stick moves the close-up
                cpcvid_pan(g.rx > 900 ? 8 : g.rx < -900 ? -8 : 0, g.ry > 900 ? -2 : g.ry < -900 ? 2 : 0);
            }
        }
    }
    if ((down & ~pad_was) & GP_R) {
        if (at == AT_RUN) keyboard = !keyboard;
    }
    pad_was = down;
}

// everything held, as the CPC's keys
static void cpc_controls(void) {
    if (typist_busy()) return;
    memset(cpc.keys, 0xFF, sizeof cpc.keys);
    const uint8_t *k = STICK_KEYS[opts.stick % STICK_N];
    if (!keyboard) {
        for (int i = 0; i < 6; i++)
            if (in.held >> i & 1) cpc_key(k[i], true);
        if (in.key >= 0 && in.key < 10) cpc_key(opts.key[in.key] ? opts.key[in.key] - 1 : DIGIT[in.key], true);
        else if (in.key == CVIN_STAR) cpc_key(K_SPACE, true);
    } else {
        if (in.held & CVIN_FIRE_L) cpc_key(kb_key(), true);
        if (shift_on) cpc_key(K_SHIFT, true);
        if (ctrl_on) cpc_key(K_CTRL, true);
    }
    for (int i = 0; i < 6; i++)
        if (second >> i & 1) cpc_key(STICK2[i], true);
    if (pad_was & GP_L) cpc_key(K_RETURN, true);
    int sh = usb_shift;
    for (int i = 0; i < 8; i++)
        if (usb[i].usage) {
            cpc_key(usb[i].key, true);
            if (usb[i].shift >= 0) sh = usb[i].shift;
        }
    if (sh) cpc_key(K_SHIFT, true);
    if (usb_ctrl) cpc_key(K_CTRL, true);
    memcpy(held_keys, cpc.keys, sizeof held_keys);
}

// the stick's steps on a page, repeated while it's held
static uint8_t steps(void) {
    const uint8_t d = in.held & 15;
    if (!d) {
        repeat = 0;
        return pressed & 15;
    }
    repeat++;
    return (pressed & 15) | (repeat > 24 && repeat % 5 == 0 ? d : 0);
}

static void keyboard_step(void) {
    const uint8_t s = steps();
    kb_move(s & CVIN_RIGHT ? 1 : s & CVIN_LEFT ? -1 : 0, s & CVIN_DOWN ? 1 : s & CVIN_UP ? -1 : 0);
    if (pressed & CVIN_FIRE_L) {        // SHIFT and CTRL stay down until they're pressed again
        if (kb_key() == K_SHIFT) shift_on = !shift_on;
        if (kb_key() == K_CTRL) ctrl_on = !ctrl_on;
    }
    if (pressed & CVIN_FIRE_R) kb_top = !kb_top;
    if (keyed >= 0 && keyed < 10) opts.key[keyed] = (uint8_t)(kb_key() + 1);
    if (keyed == CVIN_HASH || keyed == CVIN_STAR) {
        keyboard = shift_on = ctrl_on = false;
        keyed = -1;
    }
}

// ---- the pages ---------------------------------------------------------------------------------
static const char *disk_name(int i) {   // the part of its name that says which it is
    static char s[20];
    const char *n = store_set[i].name;
    const char *p = strstr(n, "(Dis");
    if (!p) p = strstr(n, "(Side");
    snprintf(s, sizeof s, "%.18s", p && store_nset > 1 ? p : n);
    char *const e = strrchr(s, '.');
    if (e && (strlen(e) == 4)) *e = 0;
    return s;
}

enum { M_GO, M_KEYS, M_DISK, M_DISKB, M_FILE, M_VIEW, M_MOVE, M_SOUND, M_STICK, M_MACHINE, M_RESTART, M_N };
static int pick[2];                     // the disk shown for each drive

static void menu_draw(void) {
    char s[40];
    pg_clear();
    pg_text(1, 2, C_YELLOW, C_BLACK, "AMSTRAD CPC");
    pg_text(1, 26, C_GREY, C_BLACK, m6128 ? "6128" : " 464");
    for (int i = 0; i < M_N; i++) {
        static const char *const NAME[M_N] = {"BACK TO THE GAME", "KEYBOARD", "DISK", "DISK B", "START WITH", "SCREEN", "MOVE THE CLOSE UP", "SOUND", "STICK", "MACHINE", "START AGAIN"};
        const int r = 4 + i + (i > 1) + (i > 4) + (i > 9);
        const uint8_t p = i == row ? C_BLUE : C_BLACK;
        pg_bar(r, p);
        const bool off = ((i == M_DISK || i == M_FILE) && !fdc_disk[0].data) || (i == M_DISKB && store_nset < 2) || (i == M_MOVE && opts.view != VIEW_CLOSE);
        pg_text(r, 2, off ? C_GREY : C_WHITE, p, NAME[i]);
        s[0] = 0;
        switch (i) {
        case M_DISK: case M_DISKB:
            if (!off || (i == M_DISKB && store_nset > 1)) {
                const int d = i - M_DISK;
                snprintf(s, sizeof s, "%c%.18s", pick[d] == store_in(d) ? ' ' : '?', pick[d] < 0 ? "EMPTY" : disk_name(pick[d]));
            }
            break;
        case M_FILE: snprintf(s, sizeof s, " %s", opts.start && opts.start <= dir.n ? dir.f[opts.start - 1].name : dir.n ? dir.f[0].name : "-"); break;
        case M_VIEW: snprintf(s, sizeof s, " %s", opts.view == VIEW_CLOSE ? "CLOSE UP" : "WHOLE"); break;
        case M_SOUND: snprintf(s, sizeof s, " %s", opts.sound ? "CONSOLE'S TONES" : "SAMPLES"); break;
        case M_STICK: snprintf(s, sizeof s, " %s", STICK_NAME[opts.stick % STICK_N]); break;
        case M_MACHINE: snprintf(s, sizeof s, " %s", opts.machine == 1 ? "464" : opts.machine == 2 ? "6128" : wants_6128() ? "AUTO: 6128" : "AUTO: 464"); break;
        default: break;
        }
        pg_text(r, 12, i == row ? C_YELLOW : C_CYAN, p, s);
    }
    pg_text(20, 2, C_GREY, C_BLACK, "LEFT AND RIGHT CHANGE A LINE");
    pg_text(21, 2, C_GREY, C_BLACK, "FIRE DOES IT   # GOES BACK");
    pg_text(22, 2, C_RED, C_BLACK, store_error());
}

static void menu_open(void) {
    at = AT_MENU;
    row = 0;
    pick[0] = store_in(0);
    pick[1] = store_in(1);
    keyboard = false;
    menu_draw();
}

static void game_go(void) {
    at = AT_RUN;
    cpcsnd_drop();
    cpcvid.view = opts.view;
    store_opts_save();
}

static void files_draw(void) {
    char s[40];
    pg_clear();
    pg_text(1, 2, C_YELLOW, C_BLACK, "WHICH FILE STARTS THE GAME?");
    if (row < first) first = row;
    if (row > first + 15) first = row - 15;
    for (int i = first; i < dir.n && i < first + 16; i++) {
        const uint8_t p = i == row ? C_BLUE : C_BLACK;
        pg_bar(4 + i - first, p);
        snprintf(s, sizeof s, "%-13s %s", dir.f[i].name, dir.f[i].basic || dir.f[i].ascii ? "BASIC" : "");
        pg_text(4 + i - first, 4, C_WHITE, p, s);
    }
    pg_text(21, 2, C_GREY, C_BLACK, "FIRE STARTS IT");
}

static void error_draw(void) {
    pg_clear();
    pg_text(2, 2, C_YELLOW, C_BLACK, "AMSTRAD CPC");
    if (!roms.os || !roms.basic || !roms.dos) {
        const bool six = wants_6128();
        int r = 5;
        pg_text(r++, 2, C_WHITE, C_BLACK, "COPY THE CPC'S ROMS TO THE");
        pg_text(r++, 2, C_WHITE, C_BLACK, "CARD'S /BIOS FOLDER. MISSING:");
        r++;
        if (!roms.os || !roms.basic) {
            pg_text(r++, 2, C_RED, C_BLACK, six ? "CPC6128.ROM   (32K)" : "CPC464.ROM   (32K)");
            pg_text(r++, 2, C_GREY, C_BLACK, six ? " OR OS6128.ROM + BASIC6128.ROM" : " OR OS464.ROM + BASIC464.ROM");
        }
        if (!roms.dos) {
            pg_text(r++, 2, C_RED, C_BLACK, "AMSDOS.ROM    (16K)");
            pg_text(r++, 2, C_GREY, C_BLACK, " OR CPCADOS.ROM");
        }
        if (store_error()[0]) pg_text(r + 1, 2, C_RED, C_BLACK, store_error());
        note("Amstrad CPC: ROMs missing");
    } else {
        pg_text(6, 2, C_RED, C_BLACK, store_error()[0] ? store_error() : "THE SNAPSHOT CAN'T BE LOADED");
        pg_text(8, 2, C_WHITE, C_BLACK, "PRESS FIRE FOR BASIC");
    }
    pg_text(21, 2, C_GREY, C_BLACK, "RESET: BACK TO THE MENU");
}

static void game_start(int file) {
    if (machine_start(file)) {
        cpcvid.pan_x = (int16_t)opts.pan_x;
        cpcvid.pan_y = (int16_t)opts.pan_y;
        game_go();
    } else {
        at = AT_ERROR;
        error_draw();
    }
}

static void begin(void) {               // what's in drive A: start it, or ask
    if (fdc_disk[0].data) dsk_dir(&fdc_disk[0], store_name, &dir);
    const bool boots = dir.boot && (!dir.n || dir.f[0].score < 30);
    if (fdc_disk[0].data && dir.n > 1 && !dir.sure && !boots && !opts.start) {
        at = AT_START;
        row = first = 0;
        files_draw();
        return;
    }
    game_start(opts.start && opts.start <= dir.n ? opts.start - 1 : 0);
}

static void menu_step(void) {
    const uint8_t s = steps();
    const bool go = pressed & (CVIN_FIRE_L | CVIN_FIRE_R);
    if (keyed == CVIN_HASH || menu_asked) {
        menu_asked = false;
        game_go();
        return;
    }
    if (!s && !go) return;
    if (s & CVIN_UP) row = (row + M_N - 1) % M_N;
    if (s & CVIN_DOWN) row = (row + 1) % M_N;
    const int d = s & CVIN_RIGHT ? 1 : s & CVIN_LEFT ? -1 : 0;
    switch (row) {
    case M_GO:
        if (go) game_go();
        break;
    case M_KEYS:
        if (go) {
            game_go();
            keyboard = true;
        }
        break;
    case M_DISK: case M_DISKB: {
        const int k = row - M_DISK;
        if (store_nset && d) pick[k] = (pick[k] + d + store_nset) % store_nset;
        if (go && pick[k] >= 0 && pick[k] != store_in(k) && store_insert(k, pick[k])) {
            pick[!k] = store_in(!k);
            if (!k) dsk_dir(&fdc_disk[0], store_name, &dir);
            game_go();
        }
        break;
    }
    case M_FILE:
        if (dir.n && d) opts.start = (uint8_t)(((opts.start ? opts.start - 1 : 0) + d + dir.n) % dir.n + 1);
        if (go && dir.n) game_start(opts.start ? opts.start - 1 : 0);
        break;
    case M_VIEW:
        if (d || go) opts.view = !opts.view;
        break;
    case M_MOVE:
        if (go && opts.view == VIEW_CLOSE) {
            game_go();
            at = AT_MOVE;
        }
        break;
    case M_SOUND:
        if (d || go) opts.sound = !opts.sound;
        break;
    case M_STICK:
        if (d || go) opts.stick = (uint8_t)((opts.stick + (d ? d : 1) + STICK_N) % STICK_N);
        break;
    case M_MACHINE:
        if (d) opts.machine = (uint8_t)((opts.machine + d + 3) % 3);
        if (go) game_start(opts.start ? opts.start - 1 : 0);
        break;
    default:
        if (go) game_start(opts.start ? opts.start - 1 : 0);
        break;
    }
    if (at == AT_MENU) menu_draw();
}

static void files_step(void) {
    const uint8_t s = steps();
    if (s & CVIN_UP && row) row--;
    if (s & CVIN_DOWN && row < dir.n - 1) row++;
    if (pressed & (CVIN_FIRE_L | CVIN_FIRE_R)) {
        opts.start = (uint8_t)(row + 1);
        game_start(row);
        return;
    }
    if (s) files_draw();
}

// ---- running the CPC -----------------------------------------------------------------------------
// A list's time, in the CPC's microseconds << 16
#define PCM_US   ((uint64_t)ARC_PCM_PERIOD_T * 1000000u * 65536u / ARC_CONSOLE_HZ)
#define PLAIN_US ((uint64_t)ARC_FRAME_T * 1000000u * 65536u / ARC_CONSOLE_HZ)
#define TURBO_BUDGET_US 13500
static uint32_t late_lists, run_lists;  // lists the console took twice, and all of them
static uint8_t disk_busy;               // lists in a row the disk has been read in

static void frames_step(void) {         // things done once a frame of the CPC's
    static uint32_t frame;
    if (cpc.frames != frame) {
        frame = cpc.frames;
        typist_frame();
    }
}

// Pictures full of colours take longer than a list lasts to make: the lists
// after one that ran over go without a new one until the time is won back.
#define LIST_US 15900
static int32_t behind;

static CPC_HOT void run(uint64_t us16) {
    const uint32_t t0 = time_us_32();
    cpcvid.want = behind == 0 && nescv_wants_picture(&enc);
    run_t += us16;
    cpc_run_to(run_t >> 16);
    frames_step();
    // while a disk loads, or the first command is typed, the CPC runs as fast as it can
    const bool reading = cpc.motor && cpc_now() - fdc_last() < 60000;
    if (!reading) disk_busy = 0;
    else if (disk_busy < 255) disk_busy++;
    if (typist_busy() || disk_busy > 20) {
        while (time_us_32() - t0 < TURBO_BUDGET_US) {
            cpcvid.want = nescv_wants_picture(&enc);
            run_t += 2000ull << 16;
            cpc_run_to(run_t >> 16);
            frames_step();
        }
        cpcsnd_run();
        cpcsnd_drop();
    }
    cpcsnd_run();
    cpcsnd_frame();
}

// ---- the lists ------------------------------------------------------------------------------------
static uint8_t after;                   // plain sound-only lists to go after the samples

static size_t make_list(void) {
    static bool samples = true;
    const bool running = at == AT_RUN || at == AT_MOVE;
    const bool pcm = running && (!opts.sound || cpcsnd_busy());
    if (pcm) {
        int16_t s[ARC_PCM_N];
        samples = true;
        after = 2;
        cpcsnd_take(s, ARC_PCM_N);
        return nescv_pcm_list(&enc, arc_dac_samples(&dac, s, ARC_PCM_N), list);
    }
    uint8_t psg[24];
    int n;
    if (samples || !running) n = arc_dac_silence(&dac, psg);
    else n = cpcsnd_tones(psg);
    if (after) {
        after--;
        return arc_list_after(list, psg, n);
    }
    samples = false;
    cpcsnd_drop();
    return nescv_tv_frame(&enc, psg, n, list);
}

static void on_exit_save(void) {
    static char s[48];                  // for the menu's last line: pictures a second, late lists
    if (run_lists > 300) {
        snprintf(s, sizeof s, "Amstrad CPC %u/s %uL", (unsigned)((enc.stats.flips + enc.stats.same) * 59 / run_lists), (unsigned)late_lists);
        note(s);
    }
    store_flush();
}

int main(void) {
    static const cvf_config_t cfg = {gbkernel_bin, GBKERNEL_BIN_LEN, handoff_bin, HANDOFF_BIN_LEN};
    cvf_start(&cfg);                    // first: the console is parked, waiting
    cvd_start();
    nescv_init(&enc);
    arc_dac_init(&dac);
    cvin_init(&in);
    cpcvid_init();
    cpcvid.band = on_band;
    cpcvid.done = on_done;
    cpcsnd_init(ARC_PCM_PERIOD_T, ARC_PCM_N);
    note("Amstrad CPC");
    pg_clear();
    pg_text(11, 11, C_YELLOW, C_BLACK, "AMSTRAD CPC");
    page_draw();

    bool started = false, pending = false;
    size_t len = 0;
    uint32_t seen = 0, lists = 0;
    for (;;) {
        const uint32_t now = time_us_32();
        cvf_task(now);
        cvusb_task();
        cvkey_t k;
        while (started && cvusb_key(&k)) usb_in(&k);
        if (pending && cvf_publish(list, len)) pending = false;
        if (pending || cvf_frames() == seen) {
            if (!started) continue;
            if (store_scan() && at == AT_RUN) store_step(now);
            continue;
        }
        const uint32_t f = cvf_frames();
        if (at == AT_RUN) {
            if (seen && f != seen + 1) late_lists += f - seen - 1;
            run_lists += f - seen;
        }
        seen = f;
        if (!started && ++lists > 20) {     // (the first page is on the screen: the card now)
            started = true;
            const bool ps = cvpsram_init();
            const bool card = store_start();
            cvf_on_exit(on_exit_save);
            cvusb_start();
            const cvl_t *b = cvf_launch();
            bool ok = true;
            if (ps && card && b && b->path[0]) ok = store_open();
            store_opts_load();
            if (!ok) {                      // (say what's wrong with the file, the ROMs first)
                store_roms(wants_6128(), os_rom, &roms);
                at = AT_ERROR;
                error_draw();
            } else {
                begin();
            }
            seen = cvf_frames();
        }
        if (started) {
            controls();
            switch (at) {
            case AT_RUN:
                if (keyboard) keyboard_step();
                if (keyed == CVIN_HASH || menu_asked) {
                    menu_asked = false;
                    menu_open();
                    break;
                }
                cpc_controls();
                break;
            case AT_MOVE:
                cpcvid_pan(in.held & CVIN_RIGHT ? 8 : in.held & CVIN_LEFT ? -8 : 0, in.held & CVIN_DOWN ? 2 : in.held & CVIN_UP ? -2 : 0);
                cpc_keys_up();
                if (pressed & (CVIN_FIRE_L | CVIN_FIRE_R) || keyed >= 0) {
                    at = AT_RUN;
                    opts.pan_x = (uint16_t)cpcvid.pan_x;
                    opts.pan_y = (uint16_t)cpcvid.pan_y;
                    store_opts_save();
                }
                break;
            case AT_MENU: menu_step(); break;
            case AT_START: files_step(); break;
            default:
                if ((pressed & (CVIN_FIRE_L | CVIN_FIRE_R)) && roms.os && roms.basic && roms.dos) game_start(0);
                break;
            }
        }
        if (at == AT_RUN || at == AT_MOVE) run(!opts.sound || cpcsnd_busy() ? PCM_US : PLAIN_US);
        else page_draw();
        len = make_list();
        pending = true;
        behind += (int32_t)(time_us_32() - now) - LIST_US;
        if (behind < 0) behind = 0;
        if (behind > 60000) behind = 60000;
    }
}
