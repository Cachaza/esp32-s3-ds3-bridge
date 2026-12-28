// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"
#include <math.h>

// Feature D3, v1. All percentages use integer units. Sources 12..15
// are D-pad U/R/D/L. Destination 16 disables a button. PS is reserved.
typedef struct {
    uint8_t version, dead[2], anti[2], curve[2], hair[2];
    uint8_t aim, gain, invert, strong, weak, map[16], turbo, options;
} profile_t;
_Static_assert(sizeof(profile_t)==32, "Studio wire format must be 32 bytes");
#define DEFAULT_PROFILE ((profile_t){.version=1,.gain=100,.strong=100,.weak=1, \
    .map={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}})

// Four two-bit options in the formerly zero byte. Zero keeps legacy behavior.
// 10 Hz leaves two complete 22.5 ms reports per 50 ms half-cycle.
// D3 byte 30 keeps legacy R1 rates unchanged. Bit 7 selects R2, bit 6 varies timing.
enum { TURBO_R2=0x80, TURBO_VARY=0x40, MAX_HZ=10, BURST_MASK=3, AIM_SHIFT=2, LEFT_SHIFT=4, RIGHT_SHIFT=6 };
static inline uint8_t turbo_hz(const profile_t *p) { return p->turbo & ~(TURBO_R2|TURBO_VARY); }
static inline unsigned aim_button(const profile_t *p) { return (p->options>>AIM_SHIFT)&3; }
static inline bool valid_profile(const profile_t *p) {
    if (p->version!=1 || p->aim>2 || p->gain>200 || p->invert>1 || p->strong>100 ||
        p->weak>1 || turbo_hz(p)>MAX_HZ || aim_button(p)==3 ||
        (p->options&BURST_MASK)==3 || (!turbo_hz(p) && ((p->options&BURST_MASK) || (p->turbo&TURBO_VARY)))) return false;
    for (int i=0;i<2;i++)
        if (p->dead[i]>=100 || p->anti[i]>100 || p->curve[i]>2 || p->hair[i]>100) return false;
    for (int i=0;i<16;i++) if (p->map[i]>16) return false;
    return true;
}

enum { R1_MASK=1u<<5, R2_MASK=1u<<7, PS_MASK=1u<<12 };

// Per connection. Only complete reports commit a shortcut, so an early
// fragment and its continuation cannot flip the switch twice.
typedef struct {
    bool paused, armed, ps, used, ps_tap, r2;
    uint8_t shoulders, swallowed;
    bool dpad, swallow_hat, slots; // slots: PS+Left/Right can switch profiles
    int8_t cycle; // set by one complete report
    uint8_t hz;
    int64_t ps_since, show_until;
} turbo_switch_t;

// UI estimates: distinguish a deliberate half-second hold from a PS tap,
// then allow a glance at the printed LED numbers after releasing the pad.
enum { RATE_HOLD_US=500000, RATE_VIEW_US=1500000 };

static inline uint8_t trigger_mask(const turbo_switch_t *s) {
    return !s->hz ? 0 : s->r2 ? R2_MASK : R1_MASK;
}

// Without Turbo or another profile, PS and its combinations pass through.
// Finish suppressing a gesture if its feature turns off midway.
static inline bool shortcut_active(const turbo_switch_t *s) {
    return s->hz || s->slots || s->used || s->swallowed || s->swallow_hat;
}
static inline bool shortcut_hat(const turbo_switch_t *s,uint8_t hat) {
    return (s->hz && (hat==0 || hat==4)) || (s->slots && (hat==2 || hat==6));
}

// Include residual pressure when suppressing a shortcut. Releasing PS
// before R2 must never leak an analog trigger value into the game.
static inline uint8_t shoulders(pad_t raw) {
    return (raw.buttons&(R1_MASK|R2_MASK)) | (raw.r2 ? R2_MASK : 0);
}

static inline void turbo_report(turbo_switch_t *s,pad_t raw,int64_t now) {
    bool ps=raw.buttons&PS_MASK;
    uint8_t mask=trigger_mask(s), down=shoulders(raw);
    s->ps_tap=false;
    s->cycle=0;
    if (ps && !s->ps) s->ps_since=now;
    s->swallowed&=down;
    if (ps && (down&mask)) {
        s->used=true;
        if (!(s->shoulders&mask)) {
            s->swallowed|=mask;
            if (s->armed) {
                s->paused=!s->paused;
                s->show_until=0; // show the new pause state immediately
            }
        }
    }
    // Only a new straight press changes rate or profile. Swallow the
    // whole gesture, including diagonal transitions, until centered.
    if (raw.hat==8) s->swallow_hat=false;
    else if (ps && !s->dpad && shortcut_hat(s,raw.hat)) {
        s->used=s->swallow_hat=true;
        if (s->armed && (raw.hat==2 || raw.hat==6)) s->cycle=raw.hat==2 ? 1 : -1;
        else if (s->armed) {
            s->show_until=now+RATE_VIEW_US;
            if (raw.hat==0 && s->hz<MAX_HZ) s->hz++;
            if (raw.hat==4 && s->hz>1) s->hz--;
        }
    }
    if (ps && s->armed && s->hz && !s->used && raw.hat==8 &&
        now-s->ps_since>=RATE_HOLD_US) {
        s->used=true; // consume the query, keep short solo PS taps intact
        s->show_until=now+RATE_VIEW_US;
    }
    s->dpad=raw.hat!=8;
    if (!ps) {
        // Ignore the PS hold that woke the controller. A solo PS tap
        // otherwise reaches USB on release for one complete report.
        s->ps_tap=s->armed && s->ps && !s->used;
        s->armed=true;
        s->used=false;
    }
    s->ps=ps;
    s->shoulders=down;
}

static inline pad_t turbo_source(const turbo_switch_t *s,pad_t raw) {
    // A selector change must finish suppressing the previous shortcut.
    uint8_t hide=s->swallowed;
    if (raw.buttons&PS_MASK) hide|=trigger_mask(s)&~s->shoulders;
    raw.buttons&=~hide;
    if (hide&R2_MASK) raw.r2=0;
    if (s->swallow_hat || ((raw.buttons&PS_MASK) && !s->dpad && shortcut_hat(s,raw.hat)))
        raw.hat=8;
    raw.buttons&=~PS_MASK;
    if (s->ps_tap) raw.buttons|=PS_MASK;
    return raw;
}

// Gate the physical source before remapping. The first press goes through
// immediately. Later presses need a complete sample since the last release.
// At 10 taps/s each half-cycle still spans two measured 22.5 ms DS3 periods.
typedef struct {
    int64_t next, released_at;
    uint32_t half_us, random;
    int32_t offset;
    uint8_t rate, remainder;
    bool up, vary;
} repeat_t;

// Set both phases once per press. The difference between successive offsets
// telescopes, so each press stays within 4% of its nominal start time.
// At 10 Hz the shortest phase is 46 ms: two 22.5 ms reports + one USB tick.
static inline void repeat_interval(repeat_t *r) {
    uint32_t x=r->random; // xorshift32, seeded at the start of the hold
    x^=x<<13; x^=x>>17; x^=x<<5;
    r->random=x;
    int32_t span=20000/r->rate; // 4% of a half-period in microseconds
    int32_t offset=(int32_t)(x%(2*span+1))-span;
    int32_t numerator=500000+r->remainder;
    r->half_us=numerator/r->rate+offset-r->offset;
    r->remainder=numerator%r->rate;
    r->offset=offset;
}

static inline bool repeat_step(repeat_t *r,uint8_t hz,bool vary,bool held,int64_t now,int64_t fresh) {
    if (!hz || !held) {
        if (r->rate) *r=(repeat_t){0};
        return false;
    }
    if (r->rate!=hz || r->vary!=vary) {
        *r=(repeat_t){.rate=hz,.vary=vary,.random=(uint32_t)now};
        if (!r->random) r->random=1;
        if (vary) repeat_interval(r);
        else r->half_us=500000u/hz;
        r->next=now+r->half_us;
    } else if (now>=r->next && (!r->up || fresh>r->released_at)) {
        r->up=!r->up;
        if (r->up) r->released_at=now;
        else if (vary) repeat_interval(r);
        // Anchor to the scheduled edge, but never replay missed taps.
        r->next+=r->half_us;
        if (r->next<=now || (vary && r->next-now<45000)) r->next=now+r->half_us;
    }
    return r->up;
}

// A burst completes even after a short tap. Never queue another burst
// during one, or retrigger a held button. PS cancels outstanding pulses.
typedef struct {
    repeat_t repeat;
    uint8_t remaining;
    bool held;
} fire_t;

static inline bool fire_step(fire_t *f,uint8_t hz,bool vary,unsigned mode,bool held,bool ps,int64_t now,int64_t fresh) {
    if (!mode || !hz) {
        f->held=held;
        f->remaining=0;
        bool up=repeat_step(&f->repeat,hz,vary,held,now,fresh);
        return held && !up;
    }
    if (ps) f->remaining=0;
    else if (!f->held && held && !f->remaining) f->remaining=mode==1 ? 3 : 5;
    f->held=held;
    if (!f->remaining) {
        f->repeat=(repeat_t){0};
        return false;
    }
    bool was_up=f->repeat.up;
    bool up=repeat_step(&f->repeat,hz,vary,true,now,fresh);
    if (!was_up && up && !--f->remaining) f->repeat=(repeat_t){0};
    return !up;
}

static inline bool trigger_held(const turbo_switch_t *s,const profile_t *p,pad_t raw) {
    if (s->r2 && p->hair[1]) return raw.r2*100>=255*p->hair[1];
    return raw.buttons&trigger_mask(s);
}

// Apply pulses before remapping. Both the trigger bit and its analog axis
// must release between pulses. Off and paused leave both untouched.
static inline void trigger_output(const turbo_switch_t *s,pad_t *source,bool pressed) {
    if (!s->hz || s->paused) return;
    if (pressed) source->buttons|=trigger_mask(s);
    else source->buttons&=~trigger_mask(s);
    if (s->r2) source->r2=pressed ? 255 : 0;
}

// Use a fixed anchor, not the previous raw sample. A slow sweep therefore
// still moves. Neutral and both rails always pass through immediately.
static inline uint8_t stabilize_axis(uint8_t v,uint8_t anchor,unsigned tolerance) {
    if (!v || v==128 || v==255 || v>anchor+tolerance || anchor>v+tolerance) return v;
    return anchor;
}
static inline void stabilize(pad_t *raw,pad_t *anchor,const profile_t *p) {
    unsigned left=(p->options>>LEFT_SHIFT)&3, right=p->options>>RIGHT_SHIFT;
    raw->x=anchor->x=stabilize_axis(raw->x,anchor->x,left);
    raw->y=anchor->y=stabilize_axis(raw->y,anchor->y,left);
    raw->rx=anchor->rx=stabilize_axis(raw->rx,anchor->rx,right);
    raw->ry=anchor->ry=stabilize_axis(raw->ry,anchor->ry,right);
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

// Stages add output destinations to whatever the map selects.
static inline pad_t transform_map(pad_t raw,const profile_t *p,const uint8_t *map,uint16_t stages,int16_t yaw) {
    pad_t out=raw;
    tune_stick(&out.x,&out.y,p,0);
    tune_stick(&out.rx,&out.ry,p,1);
    // Yaw only. At 100%, 90 deg/s (1440 DS4 units) spans a half-stick.
    if (p->aim==2 || (p->aim==1 && ((raw.buttons&64) || raw.l2)))
        out.rx=limit_axis(out.rx+(p->invert?1:-1)*yaw*p->gain*127/144000);
    static const uint8_t dir[]={1,3,2,6,4,12,8,9,0};
    unsigned down=(raw.buttons&4095) | (dir[raw.hat]<<12);
    unsigned mapped=stages;
    uint8_t pressure[2]={stages&(1u<<6) ? 255 : 0,stages&(1u<<7) ? 255 : 0};
    for (int src=0;src<16;src++) {
        unsigned dest=map[src];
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
static inline pad_t transform(pad_t raw,const profile_t *p,int16_t yaw) {
    return transform_map(raw,p,p->map,0,yaw);
}

static inline uint16_t tune_motors(uint16_t v,const profile_t *p,pad_t raw) {
    unsigned aim=aim_button(p);
    bool quiet=(aim==1 && (raw.buttons&(1u<<4))) || (aim==2 && (raw.buttons&(1u<<6)));
    unsigned large=(v>>8)*p->strong/100;
    // Half-strength preset. The small motor has no variable speed.
    return quiet ? (large/2)<<8 : (large<<8) | (v&p->weak);
}
