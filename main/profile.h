// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"
#include <math.h>

// Feature D3, v1. All percentages use integer units. Sources 12..15
// are D-pad U/R/D/L. Destination 16 disables a button. PS is reserved.
typedef struct {
    uint8_t version, dead[2], anti[2], curve[2], hair[2];
    uint8_t aim, gain, invert, strong, weak, map[16], r1_hz, reserved;
} profile_t;
_Static_assert(sizeof(profile_t)==32, "Studio wire format must be 32 bytes");
#define DEFAULT_PROFILE ((profile_t){.version=1,.gain=100,.strong=100,.weak=1, \
    .map={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}})

static inline bool valid_profile(const profile_t *p) {
    if (p->version!=1 || p->aim>2 || p->gain>200 || p->invert>1 || p->strong>100 ||
        p->weak>1 || p->reserved ||
        (p->r1_hz && p->r1_hz!=5 && p->r1_hz!=8 && p->r1_hz!=10)) return false;
    for (int i=0;i<2;i++)
        if (p->dead[i]>=100 || p->anti[i]>100 || p->curve[i]>2 || p->hair[i]>100) return false;
    for (int i=0;i<16;i++) if (p->map[i]>16) return false;
    return true;
}

enum { R1_MASK=1u<<5, PS_MASK=1u<<12 };

// Per connection. Only complete reports commit a shortcut, so an early
// fragment and its continuation cannot flip the switch twice.
typedef struct {
    bool paused, armed, ps, r1, used, swallow_r1, ps_tap;
} turbo_switch_t;

static inline void turbo_report(turbo_switch_t *s,pad_t raw) {
    bool ps=raw.buttons&PS_MASK, r1=raw.buttons&R1_MASK;
    s->ps_tap=false;
    if (!r1) s->swallow_r1=false;
    if (ps && r1) {
        s->used=true;
        if (!s->r1) {
            s->swallow_r1=true;
            if (s->armed) s->paused=!s->paused;
        }
    }
    if (!ps) {
        // Ignore the PS hold that woke the controller. A solo PS tap
        // otherwise reaches USB on release for one complete report.
        s->ps_tap=s->armed && s->ps && !s->used;
        s->armed=true;
        s->used=false;
    }
    s->ps=ps;
    s->r1=r1;
}

static inline pad_t turbo_source(const turbo_switch_t *s,pad_t raw) {
    // Suppress a possible shortcut in early delivery too. Keep R1 hidden
    // if PS is released first. Ordinary R1 presses take the normal fast path.
    if (s->swallow_r1 || ((raw.buttons&PS_MASK) && !s->r1))
        raw.buttons&=~R1_MASK;
    raw.buttons&=~PS_MASK;
    if (s->ps_tap) raw.buttons|=PS_MASK;
    return raw;
}

// Gate the physical source before remapping. The first press goes through
// immediately. Later presses need a complete sample since the last release.
// At 10 taps/s each half-cycle still spans two measured 22.5 ms DS3 periods.
typedef struct {
    int64_t next, released_at;
    uint32_t half_us;
    uint8_t rate;
    bool up;
} r1_repeat_t;

static inline bool r1_step(r1_repeat_t *r,uint8_t hz,pad_t raw,int64_t now,int64_t fresh) {
    if (!hz || !(raw.buttons&R1_MASK)) {
        if (r->rate) *r=(r1_repeat_t){0};
        return false;
    }
    if (r->rate!=hz) {
        uint32_t half=500000u/hz; // equal press and release time
        *r=(r1_repeat_t){.rate=hz,.half_us=half,.next=now+half};
    } else if (now>=r->next && (!r->up || fresh>r->released_at)) {
        r->up=!r->up;
        if (r->up) r->released_at=now;
        // Anchor to the scheduled edge, but never replay missed taps.
        r->next+=r->half_us;
        if (r->next<=now) r->next=now+r->half_us;
    }
    return r->up;
}

static inline uint8_t limit_axis(int v) { return v<0 ? 0 : v>255 ? 255 : v; }
static inline void tune_stick(uint8_t *x,uint8_t *y,const profile_t *p,int i) {
    if (!(p->dead[i]|p->anti[i]|p->curve[i]) || (*x==128 && *y==128)) return;
    float dx=(*x-128)/(*x<128?128.f:127.f), dy=(*y-128)/(*y<128?128.f:127.f);
    float r=sqrtf(dx*dx+dy*dy), d=p->dead[i]*.01f, a=p->anti[i]*.01f;
    if (r<=d) { *x=*y=128; return; }
    // Preserve square corners and the angle. Only shape the unit disc.
    if (r>=1) return;
    float t=(r-d)/(1-d);
    if (p->curve[i]==1) t=t*t;
    if (p->curve[i]==2) t=t*(2-t);
    float k=(a+(1-a)*t)/r;
    *x=limit_axis(128+lroundf((*x-128)*k));
    *y=limit_axis(128+lroundf((*y-128)*k));
}

static inline pad_t transform(pad_t raw,const profile_t *p,int16_t yaw) {
    pad_t out=raw;
    tune_stick(&out.x,&out.y,p,0);
    tune_stick(&out.rx,&out.ry,p,1);
    // Yaw only. At 100%, 90 deg/s (1440 DS4 units) spans a half-stick.
    if (p->aim==2 || (p->aim==1 && ((raw.buttons&64) || raw.l2)))
        out.rx=limit_axis(out.rx+(p->invert?1:-1)*yaw*p->gain*127/144000);
    static const uint8_t dir[]={1,3,2,6,4,12,8,9,0};
    unsigned down=(raw.buttons&4095) | (dir[raw.hat]<<12);
    unsigned mapped=0;
    uint8_t pressure[2]={0};
    for (int src=0;src<16;src++) {
        unsigned dest=p->map[src];
        if (dest==16) continue;
        bool pressed=(down>>src)&1;
        uint8_t v=pressed?255:0;
        if (src==6 || src==7) {
            v=src==6?raw.l2:raw.r2;
            uint8_t threshold=p->hair[src-6];
            if (threshold) {
                pressed=v*100>=255*threshold;
                v=pressed?255:0;
            }
        }
        if (pressed) mapped|=1u<<dest;
        if ((dest==6 || dest==7) && v>pressure[dest-6]) pressure[dest-6]=v;
    }
    out.l2=pressure[0]; out.r2=pressure[1];
    out.buttons=(raw.buttons&4096) | (mapped&4095);
    out.hat=pad_hat(mapped>>12);
    return out;
}

static inline uint16_t tune_motors(uint16_t v,const profile_t *p) {
    return (((v>>8)*p->strong/100)<<8) | (v&p->weak);
}
