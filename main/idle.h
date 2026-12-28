// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"
#include "motion.h"

// User-selected PS3 auto-off interval. Keep elapsed time in esp_timer units.
#define IDLE_TIMEOUT_US (INT64_C(30) * 60 * 1000000)

typedef struct {
    int64_t last_input;
    int16_t gravity[3];
} idle_t;

static inline bool stick_active(int x, int y) {
    // At rest this pad was ~5 counts off center. Allow twice that radius
    // for drift (about 8% travel). Never apply this to gameplay input.
    x-=128;
    y-=128;
    return x*x+y*y > 10*10;
}

static inline bool pad_active(pad_t p) {
    return p.buttons || p.hat!=8 || p.l2 || p.r2 ||
           stick_active(p.x,p.y) || stick_active(p.rx,p.ry);
}

// Use a reference pose so a slow tilt counts, but a pad resting at an
// angle doesn't. Estimated motion thresholds: 1/8 g and 10 degrees/s
// (8192 counts/g and 16 counts per degree/s in motion.h).
static inline void idle_report(idle_t *idle, int64_t now, pad_t pad, const motion_t *m) {
    bool active=!idle->last_input || pad_active(pad) || m->yaw>=160 || m->yaw<=-160;
    for (int i=0;i<3;i++) {
        int delta=m->accel[i]-idle->gravity[i];
        if (delta>=1024 || delta<=-1024) active=true;
    }
    if (active) {
        idle->last_input=now;
        for (int i=0;i<3;i++) idle->gravity[i]=m->accel[i];
    }
}
