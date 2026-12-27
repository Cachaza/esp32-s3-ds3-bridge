// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"
#include "motion.h"

// USB report 1, excluding the ID. See TinyUSB host/hid_controller and
// Bluepad32 ds4_input_report_01_t. All unsupported inputs stay inactive.
typedef struct {
    uint8_t x, y, rx, ry, face_hat, buttons, ps_counter, l2, r2;
    uint8_t reserved[54];
} ds4_t;
_Static_assert(sizeof(ds4_t) == 63, "USB DS4 report must fill one 64-byte packet with ID");

static inline void put_word(uint8_t *p, uint16_t value) {
    p[0]=value;
    p[1]=value>>8;
}

static inline void ds4_motion(ds4_t *r, const motion_t *m, uint64_t us) {
    // DS4 timer ticks once per 16/3 us. reserved begins at report byte 10.
    put_word(r->reserved,us*3/16);
    put_word(r->reserved+5,m->yaw);
    for (int i=0;i<3;i++) put_word(r->reserved+9+i*2,m->accel[i]);
}

static inline ds4_t ds4_encode(pad_t p, uint8_t sequence) {
    unsigned b = p.buttons;
    return (ds4_t){
        .x=p.x, .y=p.y, .rx=p.rx, .ry=p.ry,
        .face_hat=p.hat | ((b&4)<<2) | ((b&3)<<5) | ((b&8)<<4),
        .buttons=(b>>4)&255,
        .ps_counter=(sequence<<2) | ((b>>12)&1),
        .l2=p.l2, .r2=p.r2,
        // No touch contacts. The USB adapter is bus-powered.
        .reserved={[20]=0x10, [25]=0x80, [29]=0x80}
    };
}
