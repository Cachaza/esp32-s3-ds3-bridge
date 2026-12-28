// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure logic, shared with the host tests.
#pragma once
#include "pad.h"

enum {
    REPORT_MS=22,     // DS3 cadence measured by the receiver, 44-45 Hz
    PATTERN_MS=12000, // sum of the phases below
    DEBOUNCE_MS=50,   // same as the receiver's BOOT handling
    HOLD_MS=1000      // estimate: clearly longer than a tap
};

// 0-1 s neutral, 1-4 s pad 0 alone, 4-7 s pad 1 alone, 7-11 s both, then
// neutral. Pad 0 only ever moves left X with L1. Pad 1 only moves right X
// with R1. Different half periods keep the two from moving in step.
static inline pad_t pattern_pad(int pad,uint32_t ms) {
    pad_t p=NEUTRAL;
    bool both=ms>=7000 && ms<11000;
    if (pad==0 && (both || (ms>=1000 && ms<4000))) {
        p.x=(ms/500)&1 ? 224 : 32;
        p.buttons=1u<<4;
    }
    if (pad==1 && (both || (ms>=4000 && ms<7000))) {
        p.rx=(ms/350)&1 ? 224 : 32;
        p.buttons=1u<<5;
    }
    return p;
}

typedef enum { NO_PRESS, TAP, HOLD } press_t;
typedef struct { bool armed, down, held; uint32_t since; } button_t;
// Ignore BOOT until it was seen released. A tap counts on release. A hold
// counts once, while the button is still down.
static inline press_t button_step(button_t *b,bool pressed,uint32_t ms) {
    if (!b->armed) { b->armed=!pressed; return NO_PRESS; }
    if (pressed && !b->down) { b->down=true; b->held=false; b->since=ms; }
    if (pressed && !b->held && ms-b->since>=HOLD_MS) { b->held=true; return HOLD; }
    if (!pressed && b->down) {
        b->down=false;
        if (!b->held && ms-b->since>=DEBOUNCE_MS) return TAP;
    }
    return NO_PRESS;
}
