// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "binding.h"

#ifndef DS3_SCALE
// Nominal 10-bit centers and 113 counts/g when factory data is unavailable.
#define DS3_SCALE {511,511,511,113,113,113}
#endif
typedef struct {
    int16_t accel[3], yaw;
    uint16_t raw[4];
} motion_t;

static inline int16_t scale_g(int v,int gain) {
    int n = v*8192/gain;
    return n>32767 ? 32767 : n< -32768 ? -32768 : n;
}

typedef struct { int settle, n, low, high, sum, zero; } gyro_t;
static inline int16_t yaw_rate(gyro_t *g,int v) {
    // DsHidMini MOTION.md: allow 32 reports for trim to settle. Use the
    // documented rest bounds and a 4 x 16 sample interval for zeroing.
    // Require a quiet interval before publishing. Never pass rail bias as spin.
    if (g->settle<32) { ++g->settle; return 0; }
    if (v<204 || v>819) g->n=0;
    else {
        if (!g->n) { g->low=g->high=v; g->sum=0; }
        if (v<g->low) g->low=v;
        if (v>g->high) g->high=v;
        g->sum+=v;
        if (++g->n==64) {
            int avg=(g->sum+32)/64;
            // Accept +/-3 counts of sensor noise. Only track small drift
            // after first lock, so a held turn cannot redefine the origin.
            if (g->high-g->low<=6 && (!g->zero || (avg>=g->zero-3 && avg<=g->zero+3)))
                g->zero=avg;
            g->n=0;
        }
    }
    if (!g->zero || v>1023) return 0;
    int d=g->zero-v;
    // RPCS3's nominal 123 counts per 90 deg/s, DS4 16 counts per deg/s.
    return (d>=-3 && d<=3) ? 0 : d*90*16/123;
}

static inline motion_t motion_decode(gyro_t *g,const uint8_t r[49]) {
#ifdef STUDIO_BINDING
    const uint16_t *scale=studio_binding.scale;
#else
    static const int scale[]=DS3_SCALE;
#endif
    motion_t m={0};
    for (int i=0;i<4;i++) m.raw[i]=(r[41+2*i]<<8)|r[42+2*i];
    int axes=m.raw[0]|m.raw[1]|m.raw[2];
    if (axes && axes<=1023) {
        // Linux hid-sony and SDL accelerometer order X, -Z, -Y.
        m.accel[0]=scale_g(m.raw[0]-scale[0],scale[3]);
        m.accel[1]=scale_g(scale[2]-m.raw[2],scale[5]);
        m.accel[2]=scale_g(scale[1]-m.raw[1],scale[4]);
    }
    m.yaw=yaw_rate(g,m.raw[3]);
    return m;
}
