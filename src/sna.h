// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Parrot Cart contributors
//
// sna.h -- a snapshot (.sna, versions 1 to 3 with its memory unpacked)
#pragma once
#include <stdbool.h>
#include <stdint.h>
bool sna_ok(const uint8_t *d, uint32_t n, bool *m6128);     // can be loaded, and which machine it wants
void sna_load(const uint8_t *d, uint32_t n);                // into the machine, after cpc_init()
