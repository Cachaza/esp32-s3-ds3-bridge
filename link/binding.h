// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// The stand-alone build keeps the original generated peer.h workflow.
// Studio builds have no generated header and load a local binding on boot.
#if __has_include("peer.h")
#include "peer.h"
#else
#define STUDIO_BINDING 1
#endif

typedef struct {
    uint8_t tag[8], peer[6], trim, reserved;
    uint16_t scale[6];
    uint32_t crc;
} binding_t;
_Static_assert(sizeof(binding_t)==32, "Studio pairing record, v1");

static inline bool valid_binding(const binding_t *b, uint32_t actual_crc) {
    if (memcmp(b->tag,"DS3BIND1",8) || b->reserved || b->crc!=actual_crc ||
        !memcmp(b->peer,"\0\0\0\0\0\0",6) || !memcmp(b->peer,"\xff\xff\xff\xff\xff\xff",6)) return false;
    for (int i=0;i<3;i++) {
        if (b->scale[i]>=1024 || !b->scale[i+3] || b->scale[i+3]>=b->scale[i]) return false;
    }
    return true;
}
#ifdef STUDIO_BINDING
extern binding_t studio_binding;
bool load_binding(void);
#define DS3_TRIM studio_binding.trim
#endif
