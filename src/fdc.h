// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// fdc.h -- the disk controller, an NEC uPD765A as the DDI-1 and the 6128
// wire it (polled, no interrupts, no terminal count), with a disk image
// turning under it: sectors come by at their places on the track, a byte
// every 32 us, so programs that time the disk see what they expect.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "dsk.h"

extern dsk_t fdc_disk[2];               // drives A and B (no data: no disk)
void fdc_reset(void);
void fdc_motor(bool on);
uint8_t fdc_status(void);               // $FB7E
uint8_t fdc_data_r(void);               // $FB7F
void fdc_data_w(uint8_t v);
uint64_t fdc_last(void);                // when a command last ran (cpc_now's time), for the fast loading
extern uint32_t fdc_reads;              // sectors read (for tests)
