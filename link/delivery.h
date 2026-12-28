// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
// Independent of D3 game profiles. Zero in D4[29] means legacy firmware.
enum { NORMAL=1, BETA=2 };
static inline bool valid_delivery(const uint8_t *p, size_t n) {
    if ((n!=32 && n!=60) || p[0]!=1 || (p[1]!=NORMAL && p[1]!=BETA)) return false;
    for(size_t i=2;i<n;i++) if (p[i]) return false;
    return true;
}
