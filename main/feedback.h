// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// TinyUSB delivers interrupt OUT with the ID inline, SET_REPORT without.
static inline bool ds4_motors(uint8_t id, const uint8_t *p, size_t n, uint16_t *value) {
    if (!id && n) { id=*p++; --n; }
    if (id!=5 || n<5 || !(p[0]&1)) return false;
    *value=(p[4]<<8) | (p[3]!=0);
    return true;
}
