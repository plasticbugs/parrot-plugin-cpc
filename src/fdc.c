// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// fdc.c -- see fdc.h. Written from NEC's data sheet and how the CPC's disk
// formats use the chip.
#include "fdc.h"

#include <string.h>

#include "cpc.h"

#define BYTE_US  32u                    // a byte, at 250 kbit/s
#define TRACK_B  6250u                  // bytes in a turn, at 300 turns a minute
#define SLACK_US 24u                    // the CPU this late still gets a byte (times here are to an instruction)

dsk_t fdc_disk[2];
uint32_t fdc_reads;

enum { IDLE, COMMAND, WAIT, READ, WRITE, FORMAT, RESULT };
static struct {
    uint8_t state;
    uint8_t cmd[9], ncmd, want;
    uint8_t res[7], nres, res_at;
    uint8_t pcn[4], seek_st0[4];        // each drive's track, and its seek's result
    uint8_t seek_done;                  // a bit for each: Sense Interrupt has something to say
    uint64_t seek_t[4];                 // when it gets there
    uint8_t srt;
    bool motor;
    uint64_t motor_t;
    uint64_t ready_t;                   // when the next byte (or the result) comes
    dsk_sector_t sec;                   // the sector under the head
    uint32_t len, at, copy;             // its bytes to move, how many have been
    uint8_t st0, st1, st2, r, turn;     // (turn: Read Track's sectors so far)
    uint8_t fmt[4], nfmt, fmt_n;
    uint32_t weak;                      // which copy of a weak sector comes next
    uint64_t last_t;
} f;

static dsk_t *disk(void) { return &fdc_disk[f.cmd[1] & 1]; }
static int side(void) { return disk()->sides == 2 ? f.cmd[1] >> 2 & 1 : 0; }
static int track(void) { return f.pcn[f.cmd[1] & 3]; }
static bool ready(int us) { return us < 2 && f.motor && fdc_disk[us].data; }

void fdc_reset(void) {
    memset(&f, 0, sizeof f);
    f.srt = 12;
}

void fdc_motor(bool on) {
    if (on && !f.motor) f.motor_t = cpc_now();
    f.motor = on;
}

uint64_t fdc_last(void) { return f.last_t; }

// ---- the disk turning ----------------------------------------------------------------------
// where a sector's ID begins on the track, in bytes from the index hole
static uint32_t place(int i) {
    const dsk_t *d = disk();
    uint32_t at = 80;
    dsk_sector_t s;
    const int n = dsk_sectors(d, track(), side());
    uint32_t sum = 0;
    for (int k = 0; k < n && dsk_sector(d, track(), side(), k, &s); k++) sum += 62 + (128u << (s.n > 5 ? 5 : s.n));
    const uint32_t room = TRACK_B - 146;
    uint32_t gap = d->data[d->at[track()][side()] + 0x16];
    if (n && sum + gap * (uint32_t)n > room) gap = sum < room ? (room - sum) / (uint32_t)n : 1;
    for (int k = 0; k < i && dsk_sector(d, track(), side(), k, &s); k++) at += 62 + (128u << (s.n > 5 ? 5 : s.n)) + gap;
    return at % TRACK_B;
}
// the head's place now, and the time until it is at `at`
static uint32_t head(uint64_t t) { return (uint32_t)((t - f.motor_t) / BYTE_US % TRACK_B); }
static uint64_t until(uint64_t t, uint32_t at) { return t + (uint64_t)((at + TRACK_B - head(t)) % TRACK_B) * BYTE_US; }

// ---- results -----------------------------------------------------------------------------
static void result(int n, uint64_t t) {
    f.state = RESULT;
    f.nres = (uint8_t)n;
    f.res_at = 0;
    f.ready_t = t;
}
static void result7(uint64_t t) {
    f.res[0] = f.st0;
    f.res[1] = f.st1;
    f.res[2] = f.st2;
    f.res[3] = f.sec.c;
    f.res[4] = f.sec.h;
    f.res[5] = f.sec.r;
    f.res[6] = f.sec.n;
    result(7, t);
}
static void fail(uint8_t st1, uint8_t st2, uint64_t t) {
    f.st0 |= 0x40;
    f.st1 |= st1;
    f.st2 |= st2;
    result7(t);
}

// ---- reading and writing sectors --------------------------------------------------------------
// Find the sector f.r (cmd: C H R N) from time t on, and set up its bytes.
static void find(uint64_t t) {
    const dsk_t *d = disk();
    const uint8_t op = f.cmd[0] & 31;
    const int n = dsk_sectors(d, track(), side());
    f.sec = (dsk_sector_t){f.cmd[2], f.cmd[3], f.r, f.cmd[5], 0, 0, 0, 0};
    if (!n) {                                                   // nothing recorded here: two turns, then no
        fail(0x01, 0, until(t, 0) + 2ull * TRACK_B * BYTE_US);
        return;
    }
    // the sectors in the order they come by
    int best = -1;
    uint64_t best_t = 0;
    bool wrong_c = false, bad_c = false;
    for (int i = 0; i < n; i++) {
        dsk_sector_t s;
        dsk_sector(d, track(), side(), i, &s);
        if (op == 0x02) {                                       // read a track: all of them from the index, any ID
            if (i == f.turn % n) best = i, best_t = until(t, place(i));
            continue;
        }
        if (s.r != f.r || s.n != f.cmd[5] || s.h != f.cmd[3]) continue;
        if (s.c != f.cmd[2]) {
            wrong_c = true;
            bad_c |= s.c == 0xFF;
            continue;
        }
        const uint64_t when = until(t, place(i));
        if (best < 0 || when < best_t) {
            best = i;
            best_t = when;
        }
    }
    if (best < 0) {
        fail(0x04, (uint8_t)((wrong_c ? 0x10 : 0) | (bad_c ? 0x02 : 0)), until(t, 0) + 2ull * TRACK_B * BYTE_US);
        return;
    }
    dsk_sector(d, track(), side(), best, &f.sec);
    if (op != 0x02 && (f.sec.st1 & 0x20) && !(f.sec.st2 & 0x20)) {            // the ID itself reads wrong
        f.st2 |= f.sec.st2 & 0x40;
        fail(0x20, 0, best_t + 10 * BYTE_US);
        return;
    }
    const bool deleted = f.sec.st2 & 0x40, want_deleted = op == 0x0C;
    if ((op == 0x06 || op == 0x0C) && deleted != want_deleted) {
        if (f.cmd[0] & 0x20) {                                  // skip it
            if (f.r == f.cmd[6]) {
                f.st2 |= 0x40;
                fail(0x80, 0, best_t + 60 * BYTE_US);
                return;
            }
            f.r++;
            find(best_t + 60 * BYTE_US);
            return;
        }
        f.st2 |= 0x40;
    }
    f.len = f.cmd[5] ? 128u << (f.cmd[5] > 7 ? 7 : f.cmd[5]) : f.cmd[8] < 128 && f.cmd[8] ? f.cmd[8] : 128;
    f.at = 0;
    f.copy = 0;
    const uint32_t one = 128u << (f.sec.n > 6 ? 6 : f.sec.n);
    if (f.sec.len >= 2 * one && f.sec.len % one == 0) f.copy = f.weak++ % (f.sec.len / one) * one;     // several copies: a weak sector
    f.ready_t = best_t + 62 * BYTE_US;                          // the ID, its gap, the data's mark
    f.state = op == 0x05 || op == 0x09 ? WRITE : READ;
    fdc_reads++;
}

// a sector's last byte is over at t: the next one, or the end
static void sector_done(uint64_t t) {
    const uint8_t op = f.cmd[0] & 31;
    t += 2 * BYTE_US;                                           // its checksum
    if (op == 0x02) {                                           // (a bad one doesn't stop it, the count does)
        f.st1 |= f.sec.st1 & 0x20;
        f.st2 |= f.sec.st2 & 0x20;
        if (++f.turn == f.cmd[6]) fail(0x80, 0, t);
        else find(t);
        return;
    }
    if (op == 0x05 || op == 0x09) {
        uint8_t *e = NULL;                                      // the image's note of it: good again, deleted or not
        dsk_t *d = disk();
        const uint32_t base = d->at[track()][side()];
        for (int i = 0; i < dsk_sectors(d, track(), side()); i++) {
            dsk_sector_t s;
            dsk_sector(d, track(), side(), i, &s);
            if (s.at == f.sec.at) e = d->data + base + 0x18 + 8 * i;
        }
        if (e) {
            e[4] = 0;
            e[5] = op == 0x09 ? 0x40 : 0;
        }
        dsk_touch(d, f.sec.at, f.sec.len < f.len ? f.sec.len : f.len);
        dsk_touch(d, base, 256);
    } else if ((f.sec.st1 & 0x20) || (f.sec.st2 & 0x20)) {      // it reads wrong
        fail(f.sec.st1 & 0x20 ? 0x20 : 0, f.sec.st2 & 0x20, t);
        return;
    }
    if (f.st2 & 0x40) {                                         // a deleted one met without a skip ends it
        if (f.r == f.cmd[6]) f.st1 |= 0x80, f.st0 |= 0x40;
        result7(t);
        return;
    }
    if (f.r == f.cmd[6]) {                                      // the last one: no terminal count on a CPC
        fail(0x80, 0, t);
        return;
    }
    f.r++;
    find(t);
}

static uint8_t sector_byte(void) {
    const uint32_t one = 128u << (f.sec.n > 6 ? 6 : f.sec.n);
    uint32_t i = f.at + f.copy;
    if (f.copy + one <= f.sec.len && f.at >= one) i = f.at;
    return i < f.sec.len ? disk()->data[f.sec.at + i] : 0x4E;
}

// the bytes nobody took in time: the command ends with an overrun
static bool overrun(uint64_t t) {
    if (t <= f.ready_t + BYTE_US + SLACK_US) return false;
    // (the chip finds it at the byte after, and says so once the sector has gone by)
    fail(0x10, 0, f.ready_t + (uint64_t)(f.len - f.at) * BYTE_US);
    return true;
}

// ---- commands ----------------------------------------------------------------------------
static int length(uint8_t op) {
    switch (op & 31) {
    case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C: case 0x11: case 0x19: case 0x1D: return 9;
    case 0x03: case 0x0F: return 3;
    case 0x04: case 0x07: case 0x0A: return 2;
    case 0x0D: return 6;
    default: return 1;
    }
}

static void seek(int us, int to, uint64_t t) {
    const int from = f.pcn[us];
    int steps = to > from ? to - from : from - to;
    const bool rdy = ready(us);
    if (!rdy) steps = 0;
    // some loaders ask again and again until it's there: the head goes on, it doesn't start over
    if ((f.seek_done & 1 << us) && t < f.seek_t[us] && !steps && rdy) return;
    f.seek_t[us] = t + 10 + (uint64_t)steps * (16u - f.srt) * 2000u;
    f.seek_done |= (uint8_t)(1 << us);
    f.seek_st0[us] = (uint8_t)((rdy ? 0x20 : us < 2 ? 0x48 : 0x60 | 0x10) | (f.cmd[1] & 7));
    f.pcn[us] = (uint8_t)to;
}

static void run(void) {
    const uint64_t t = cpc_now();
    const uint8_t op = f.cmd[0] & 31;
    const int us = f.cmd[1] & 3;
    f.last_t = t;
    f.state = IDLE;
    f.st0 = f.cmd[1] & 7;
    f.st1 = f.st2 = 0;
    switch (op) {
    case 0x03: f.srt = f.cmd[1] >> 4; break;
    case 0x04:                                                  // sense the drive
        f.res[0] = (uint8_t)((f.cmd[1] & 7) | (f.pcn[us] ? 0 : 0x10) | (ready(us) ? 0x20 : 0) |
                             (us < 2 && fdc_disk[us].data && fdc_disk[us].wp ? 0x40 : 0));
        result(1, t);
        break;
    case 0x07: seek(us, 0, t); break;
    case 0x0F: seek(us, f.cmd[2], t); break;
    case 0x08: {                                                // the seeks that are over
        for (int i = 0; i < 4; i++)
            if ((f.seek_done & 1 << i) && t >= f.seek_t[i]) {
                f.seek_done &= (uint8_t)~(1 << i);
                f.res[0] = f.seek_st0[i];
                f.res[1] = f.pcn[i];
                result(2, t);
                return;
            }
        f.res[0] = 0x80;
        result(1, t);
        break;
    }
    case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C: case 0x11: case 0x19: case 0x1D:
        f.r = f.cmd[4];
        f.turn = 0;
        f.sec = (dsk_sector_t){f.cmd[2], f.cmd[3], f.cmd[4], f.cmd[5], 0, 0, 0, 0};
        if (!ready(us)) {
            f.st0 |= 0x08;
            fail(0, 0, t + 100);
        } else if ((op == 0x05 || op == 0x09) && disk()->wp) {
            fail(0x02, 0, t + 100);
        } else {
            find(t + 100);
        }
        break;
    case 0x0A: {                                                // the next ID to come by
        f.sec = (dsk_sector_t){0, 0, 0, 0, 0, 0, 0, 0};
        if (!ready(us)) {
            f.st0 |= 0x08;
            fail(0, 0, t + 100);
            break;
        }
        const int n = dsk_sectors(disk(), track(), side());
        if (!n) {
            fail(0x01, 0, until(t, 0) + 2ull * TRACK_B * BYTE_US);
            break;
        }
        int best = 0;
        uint64_t best_t = ~0ull;
        for (int i = 0; i < n; i++) {
            const uint64_t when = until(t, place(i));
            if (when < best_t) best_t = when, best = i;
        }
        dsk_sector(disk(), track(), side(), best, &f.sec);
        result7(best_t + 10 * BYTE_US);
        break;
    }
    case 0x0D:                                                  // format a track: 4 bytes for each sector
        f.sec = (dsk_sector_t){0, 0, 0, f.cmd[2], 0, 0, 0, 0};
        if (!ready(us)) {
            f.st0 |= 0x08;
            fail(0, 0, t + 100);
        } else if (disk()->wp || !dsk_sectors(disk(), track(), side())) {
            fail(0x02, 0, t + 100);
        } else {
            f.state = FORMAT;
            f.nfmt = f.fmt_n = 0;
            f.ready_t = until(t, 0) + 80 * BYTE_US;
        }
        break;
    default:
        f.res[0] = 0x80;
        result(1, t);
        break;
    }
}

// a formatted sector: only over one the image has with the same number and
// size (the image's layout stays)
static void format_one(void) {
    dsk_t *d = disk();
    for (int i = 0; i < dsk_sectors(d, track(), side()); i++) {
        dsk_sector_t s;
        dsk_sector(d, track(), side(), i, &s);
        if (s.r != f.fmt[2] || s.n != f.fmt[3]) continue;
        memset(d->data + s.at, f.cmd[5], s.len);
        dsk_touch(d, s.at, s.len);
        return;
    }
    f.st1 |= 0x02;
}

uint8_t fdc_status(void) {
    const uint64_t t = cpc_now();
    uint8_t v = 0;
    for (int i = 0; i < 4; i++)
        if ((f.seek_done & 1 << i) && t < f.seek_t[i]) v |= (uint8_t)(1 << i);
    switch (f.state) {
    case IDLE: return v | 0x80;
    case COMMAND: return v | 0x90;
    case READ: f.last_t = t; if (!overrun(t)) return (uint8_t)(v | 0x70 | (t >= f.ready_t ? 0x80 : 0)); break;
    case WRITE: f.last_t = t; if (!overrun(t)) return (uint8_t)(v | 0x30 | (t >= f.ready_t ? 0x80 : 0)); break;
    case FORMAT: f.last_t = t; return (uint8_t)(v | 0x30 | (t >= f.ready_t ? 0x80 : 0));
    default: break;
    }
    // the result, when it's there (until then the chip is still at it)
    return t >= f.ready_t ? v | 0xD0 : v | (f.nres > 1 ? 0x30 : 0x10);
}

uint8_t fdc_data_r(void) {
    const uint64_t t = cpc_now();
    if (f.state == READ && !overrun(t)) {
        const uint8_t v = sector_byte();
        if (t < f.ready_t) return v;                            // (too early: the byte is still to come)
        f.ready_t += BYTE_US;
        if (++f.at >= f.len) sector_done(f.ready_t);
        return v;
    }
    if (f.state == RESULT && t >= f.ready_t) {
        const uint8_t v = f.res[f.res_at++];
        if (f.res_at >= f.nres) f.state = IDLE;
        return v;
    }
    return 0xFF;
}

void fdc_data_w(uint8_t v) {
    const uint64_t t = cpc_now();
    switch (f.state) {
    case IDLE:
        f.cmd[0] = v;
        f.ncmd = 1;
        f.want = (uint8_t)length(v);
        f.state = COMMAND;
        if (f.want == 1) run();
        break;
    case COMMAND:
        f.cmd[f.ncmd++] = v;
        if (f.ncmd == f.want) run();
        break;
    case WRITE:
        if (overrun(t) || t < f.ready_t) break;
        if (f.at < f.sec.len) disk()->data[f.sec.at + f.at] = v;
        f.ready_t += BYTE_US;
        if (++f.at >= f.len) sector_done(f.ready_t);
        break;
    case FORMAT:
        if (t < f.ready_t) break;
        f.fmt[f.nfmt++] = v;
        f.ready_t += BYTE_US;
        if (f.nfmt < 4) break;
        f.nfmt = 0;
        format_one();
        f.ready_t += (uint64_t)(58 + (128u << (f.fmt[3] > 6 ? 6 : f.fmt[3])) + f.cmd[4]) * BYTE_US;
        if (++f.fmt_n >= f.cmd[3]) {
            f.sec.c = f.fmt[0];
            f.sec.h = f.fmt[1];
            f.sec.r = f.fmt[2];
            if (f.st1) f.st0 |= 0x40;
            result7(f.ready_t);
        }
        break;
    default: break;
    }
}
