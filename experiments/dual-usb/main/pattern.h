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

// Divide the same six seconds of isolated motion among the requested
// players, then move them together for four seconds. Leave a second of
// neutral reports at either end. Each player owns a distinct stick axis.
static inline pad_t pattern_pad(int pad,int pads,uint32_t ms) {
    pad_t p=NEUTRAL;
    if (ms<1000 || ms>=11000) return p;
    if (ms<7000 && (ms-1000)/(6000/pads)!=(unsigned)pad) return p;
    // Use the two original half-periods so adjacent pads move out of step.
    uint8_t axis=(ms/((pad&1)?350:500))&1 ? 224 : 32;
    if (pad==0) p.x=axis;
    if (pad==1) p.rx=axis;
    if (pad==2) p.y=axis;
    if (pad==3) p.ry=axis;
    p.buttons=1u<<(4+(pad&1));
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
