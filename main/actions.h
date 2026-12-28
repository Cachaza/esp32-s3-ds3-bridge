// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "settings.h"

// Physical sources that can latch or act as a modifier. Triggers have
// analog actions instead, and the D-pad and PS keep their shortcuts.
enum { ACTION_SOURCES=0x0f3f, NO_SHIFT=16 };

static inline uint16_t toggle_mask(const extra_t *e) { return e->toggles[0] | e->toggles[1]<<8; }
static inline uint16_t shift_mask(const extra_t *e) { return e->shift<NO_SHIFT ? 1u<<e->shift : 0; }

// Validate against the base it is stored with. Turbo and hair triggers
// restrict which actions can share a control.
static inline bool valid_extra(const profile_t *p,const extra_t *e) {
    uint16_t toggles=toggle_mask(e), shift=shift_mask(e);
    bool r2=p->turbo&TURBO_R2;
    if (e->shift>NO_SHIFT || ((toggles|shift)&~ACTION_SOURCES) || (toggles&shift) || e->notify>1) return false;
    if (turbo_hz(p) && (r2 ? (e->stage[1] || e->reset[1]) : ((toggles|shift)&R1_MASK)!=0)) return false;
    for (int i=0;i<16;i++) if (e->layer[i]>16) return false;
    for (int i=0;i<2;i++)
        if (e->stage[i]>100 || (e->stage[i] && e->stage[i]<=p->hair[i]) || e->action[i]>15 ||
            e->reset[i]>100 || (e->reset[i] && !p->hair[i])) return false;
    for (int i=0;i<4;i++) if (e->low[i]>=e->center[i] || e->center[i]>=e->high[i]) return false;
    return true;
}

typedef struct {
    uint8_t mark;       // peak while down, trough after a reset
    bool down, partial; // partial: released by a reset, still above hair
} reset_t;

typedef struct {
    uint16_t held, latched, stages; // stages holds output destinations
    bool shifted;
    reset_t trigger[2];
} actions_t;
// Treat every button as already down. One held across a profile change or
// a link gap must be released before it can latch.
#define ACTIONS_RESET ((actions_t){.held=0xffff})

static inline bool reached(int v,int percent) { return v*100>=255*percent; }

static inline void reset_report(reset_t *t,uint8_t v,uint8_t hair,uint8_t reset) {
    if (!reached(v,hair)) *t=(reset_t){0};
    else if (!t->down && !t->partial) *t=(reset_t){.mark=v,.down=true};
    else if (t->down ? v>t->mark : v<t->mark) t->mark=v;
    else if (reached(t->down ? t->mark-v : v-t->mark,reset))
        *t=(reset_t){.mark=v,.down=!t->down,.partial=t->down};
}

// Run on every early and complete report, after shortcut suppression and
// before Turbo. Repeating a sample changes nothing, so an early fragment
// and its continuation count as one press.
static inline void actions_report(actions_t *a,const profile_t *p,const extra_t *e,pad_t source) {
    a->latched^=source.buttons & ~a->held & toggle_mask(e);
    a->held=source.buttons;
    a->shifted=source.buttons&shift_mask(e);
    a->stages=0;
    for (int i=0;i<2;i++) {
        uint8_t v=i ? source.r2 : source.l2;
        if (e->stage[i] && reached(v,e->stage[i])) a->stages|=1u<<e->action[i];
        if (e->reset[i]) reset_report(&a->trigger[i],v,p->hair[i],e->reset[i]);
    }
}

static inline uint8_t calibrate_axis(int v,int low,int center,int high) {
    if (v<=low) return 0;
    if (v>=high) return 255;
    if (v<center) return ((v-low)*128+(center-low)/2)/(center-low);
    return 128+((v-center)*127+(high-center)/2)/(high-center);
}
static inline pad_t calibrate(pad_t raw,const extra_t *e) {
    uint8_t *axis[]={&raw.x,&raw.y,&raw.rx,&raw.ry};
    for (int i=0;i<4;i++) *axis[i]=calibrate_axis(*axis[i],e->low[i],e->center[i],e->high[i]);
    return raw;
}

// Adaptive rumble follows the same toggle state as the mapped controls.
static inline pad_t with_toggles(const actions_t *a,const extra_t *e,pad_t source) {
    source.buttons=(source.buttons & ~toggle_mask(e)) | a->latched;
    return source;
}

// Only for a live pad. A lost link must stay neutral, not calibrated.
static inline pad_t actions_source(const actions_t *a,const extra_t *e,pad_t source) {
    source=calibrate(with_toggles(a,e,source),e);
    source.buttons&=~shift_mask(e);
    // Reset requires a hair trigger, so pressure alone selects the output.
    // Keep the physical L2 bit, which also gates gyro aim.
    if (e->reset[0]) source.l2=a->trigger[0].down ? 255 : 0;
    if (e->reset[1]) source.r2=a->trigger[1].down ? 255 : 0;
    return source;
}
static inline pad_t actions_output(const actions_t *a,const profile_t *p,const extra_t *e,pad_t source,int16_t yaw) {
    return transform_map(source,p,a->shifted ? e->layer : p->map,a->stages,yaw);
}
