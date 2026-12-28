#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "actions.h"
static void test_varied(void) {
    const int64_t start=INT64_C(4294967296)-10000;
    for (int hz=1;hz<=10;hz++) {
        repeat_t r={0};
        int prev=0, edge=0, min=2000000, max=0, presses=0;
        bool down=false;
        for (int t=0;presses<=1000;t+=1000) {
            assert(t<1100000000);
            bool next=!repeat_step(&r,hz,true,true,start+t,start+t/22500*22500);
            if (!t) assert(next);
            if (next==down) continue;
            if (t) assert(t-edge>=45000);
            edge=t;
            down=next;
            if (!down) continue;
            int gap=t-prev;
            if (presses) {
                if (gap<min) min=gap;
                if (gap>max) max=gap;
                assert((gap+1000)*hz>=920000 && (gap-1000)*hz<=1080000);
            }
            // One USB tick of rounding, plus <2 us of half-period truncation.
            int64_t error=(int64_t)t*hz-(int64_t)presses*1000000;
            assert(error>=-40000-2*hz && error<=40000+1000*hz);
            prev=t;
            presses++;
        }
        assert(min*hz<1000000 && max*hz>1000000);
        printf("PASS %d Hz, 1000 intervals: %d..%d ms, mean %.3f ms\n",hz,min/1000,max/1000,prev/1000000.);
        assert(!repeat_step(&r,hz,true,false,start+prev+1,start+prev));
        assert(!r.rate);
    }
    repeat_t r={0};
    assert(!repeat_step(&r,10,true,true,0,0));
    assert(repeat_step(&r,10,true,true,60000,0));
    assert(repeat_step(&r,10,true,true,300000,0)); // no fresh report
    assert(!repeat_step(&r,10,true,true,301000,301000));
    assert(r.next>=346000); // no shortened catch-up press
    assert(!repeat_step(&r,5,true,true,302000,302000) && r.rate==5);
    assert(!repeat_step(&r,5,false,true,303000,303000) && r.next==403000);
}

static void test_repeat(void) {
    profile_t p=DEFAULT_PROFILE;
    repeat_t r={0};
    bool held=true;
    const int64_t start=INT64_C(4294967296)-10000;
    assert(!repeat_step(&r,0,false,held,start,start));
    for (unsigned hz=1;hz<=255;hz++) {
        p.turbo=hz;
        bool allowed=(hz&63)<=10 && ((hz&63) || !(hz&64));
        assert(valid_profile(&p)==allowed);
        if (!allowed || hz>10) continue;
        // Count actual edges on the 1 ms retry tick across uint32 wrap.
        int presses=0, releases=0;
        bool down=false;
        for (int us=0;us<1000000;us+=1000) {
            int64_t now=start+us;
            bool next=!repeat_step(&r,hz,false,held,now,start+us/22500*22500);
            if (next!=down) { if(next) presses++; else releases++; }
            down=next;
        }
        assert(presses==hz && releases==hz && !down);
        assert(!repeat_step(&r,hz,false,false,start+1000000,start+1000000));
        assert(!r.rate);
    }
    // A held sample alone must never produce a second press after link loss.
    assert(!repeat_step(&r,10,false,held,0,0));
    assert(repeat_step(&r,10,false,held,50000,0));
    assert(repeat_step(&r,10,false,held,100000,0));
    assert(!repeat_step(&r,10,false,held,101000,101000));
    assert(repeat_step(&r,10,false,held,150000,150000));
    assert(!repeat_step(&r,0,false,held,151000,150000));
    assert(!r.rate);
    assert(!repeat_step(&r,8,false,held,152000,152000));
    assert(!repeat_step(&r,8,false,false,153000,153000));
    assert(!repeat_step(&r,8,false,held,154000,154000));
    assert(!repeat_step(&r,8,false,held,216000,216000));
    assert(repeat_step(&r,8,false,held,217000,216000));
    puts("PASS R1 Turbo rates, first press, release, re-press, disable, stale sample and timer wrap");
}
static void test_switch(void) {
    turbo_switch_t s={.hz=8};
    pad_t ps=NEUTRAL, r1=NEUTRAL, both=NEUTRAL;
    ps.buttons=PS_MASK; r1.buttons=R1_MASK; both.buttons=PS_MASK|R1_MASK;
    turbo_report(&s,ps,0); // wake button
    turbo_report(&s,NEUTRAL,0);
    assert(!turbo_source(&s,NEUTRAL).buttons && !s.paused);
    turbo_report(&s,ps,0);
    assert(!turbo_source(&s,ps).buttons);
    assert(!turbo_source(&s,both).buttons && !s.paused); // early
    turbo_report(&s,both,0);
    assert(s.paused && !turbo_source(&s,both).buttons);
    turbo_report(&s,both,0);
    assert(s.paused);
    turbo_report(&s,r1,0); // PS released first
    assert(!turbo_source(&s,r1).buttons && s.paused);
    turbo_report(&s,NEUTRAL,0);
    turbo_report(&s,r1,0);
    assert(turbo_source(&s,r1).buttons==R1_MASK);
    turbo_report(&s,both,0); // R1 was already down
    assert(s.paused && turbo_source(&s,both).buttons==R1_MASK);
    turbo_report(&s,ps,0);
    turbo_report(&s,both,0); // re-tap with PS down
    assert(!s.paused);
    turbo_report(&s,ps,0); // R1 released first
    turbo_report(&s,NEUTRAL,0);
    assert(!turbo_source(&s,NEUTRAL).buttons);
    turbo_report(&s,ps,0);
    turbo_report(&s,NEUTRAL,0);
    assert(turbo_source(&s,NEUTRAL).buttons==PS_MASK);
    turbo_report(&s,NEUTRAL,0);
    assert(!turbo_source(&s,NEUTRAL).buttons);
    puts("PASS wake, PS solo, R1 first, both release orders and repeated shortcut");
}
static void test_rate(void) {
    turbo_switch_t s={.hz=8};
    pad_t up=NEUTRAL,ps=NEUTRAL;
    ps.buttons=PS_MASK;
    up=ps; up.hat=0;
    turbo_report(&s,up,0);
    assert(s.hz==8 && turbo_source(&s,up).hat==8); // wake
    turbo_report(&s,NEUTRAL,0);
    turbo_report(&s,ps,0);
    assert(turbo_source(&s,up).hat==8 && s.hz==8); // early
    turbo_report(&s,up,0);
    turbo_report(&s,up,0);
    assert(s.hz==9 && turbo_source(&s,up).hat==8);
    pad_t released=up; released.buttons=1;
    turbo_report(&s,released,0);
    pad_t out=turbo_source(&s,released);
    assert(out.buttons==1 && out.hat==8);
    turbo_report(&s,NEUTRAL,0);
    turbo_report(&s,released,0);
    assert(turbo_source(&s,released).hat==0);
    turbo_report(&s,up,0); // PS pressed second
    assert(s.hz==9 && turbo_source(&s,up).hat==0);
    for (int i=0;i<2;i++) { turbo_report(&s,ps,0); turbo_report(&s,up,0); }
    assert(s.hz==10);
    up.hat=4; s.paused=true;
    for (int i=0;i<11;i++) { turbo_report(&s,ps,0); turbo_report(&s,up,0); }
    assert(s.hz==1 && s.paused);
    turbo_report(&s,ps,0); turbo_report(&s,NEUTRAL,0);
    assert(turbo_source(&s,NEUTRAL).buttons==0);
    assert(s.show_until==RATE_VIEW_US);
    turbo_report(&s,ps,RATE_VIEW_US);
    turbo_report(&s,ps,RATE_VIEW_US+RATE_HOLD_US-1);
    assert(!s.used);
    turbo_report(&s,ps,RATE_VIEW_US+RATE_HOLD_US);
    assert(s.used && s.show_until==2*RATE_VIEW_US+RATE_HOLD_US);
    turbo_report(&s,NEUTRAL,RATE_VIEW_US+RATE_HOLD_US+1);
    assert(!s.ps_tap && s.paused && s.hz==1);
    puts("PASS rate controls, limits, pause, wake, repeated taps and release order");
}
static void test_burst(void) {
    bool held=true;
    for (int vary=0;vary<=1;vary++)
    for (int mode=1;mode<=2;mode++) for (int hz=1;hz<=10;hz++) for(int hold=0;hold<=1;hold++) {
        fire_t f={0};
        bool down=false;
        int edges=0;
        for (int t=0;t<=5500000;t+=1000) {
            bool input=hold || t<23000;
            bool next=fire_step(&f,hz,vary,mode,input,false,t,t/22500*22500);
            if (next && !down) edges++;
            down=next;
        }
        assert(!down && edges==(mode==1?3:5));
        assert(!fire_step(&f,hz,vary,mode,false,false,5501000,5501000));
        assert(fire_step(&f,hz,vary,mode,held,false,5502000,5502000));
        assert(!fire_step(&f,hz,vary,mode,false,true,5503000,5503000));
        assert(!fire_step(&f,hz,vary,mode,false,false,6503000,6503000));
    }
    fire_t f={0};
    assert(fire_step(&f,10,false,2,held,false,0,0));
    assert(!fire_step(&f,10,false,2,false,false,50000,0));
    assert(!fire_step(&f,10,false,2,false,false,100000,0));
    assert(!fire_step(&f,0,false,2,false,false,101000,101000));
    assert(fire_step(&f,0,false,2,held,false,102000,102000));
    puts("PASS 3/5 tap bursts, 1..10 Hz, re-arm, held button, cancellation and stale input");
}
static void test_r2(void) {
    profile_t p=DEFAULT_PROFILE;
    p.turbo=TURBO_R2|8;
    assert(valid_profile(&p) && turbo_hz(&p)==8);
    turbo_switch_t s={.r2=true,.hz=8};
    pad_t pad=NEUTRAL, out;
    turbo_report(&s,pad,0);
    pad.buttons=PS_MASK|R1_MASK|R2_MASK; pad.r2=93;
    out=turbo_source(&s,pad); // early
    assert(out.buttons==R1_MASK && !out.r2 && !s.paused);
    turbo_report(&s,pad,1);
    turbo_report(&s,pad,2);
    assert(s.paused);
    pad.buttons=R1_MASK; // analog tail after PS release
    turbo_report(&s,pad,3);
    out=turbo_source(&s,pad);
    assert(out.buttons==R1_MASK && !out.r2);
    s.r2=false; // switch profiles with a shortcut still held
    assert(!turbo_source(&s,pad).r2);
    turbo_report(&s,NEUTRAL,4);
    s.r2=true; pad.buttons|=R2_MASK;
    out=turbo_source(&s,pad);
    trigger_output(&s,&out,false);
    assert(out.r2==93 && out.buttons==pad.buttons);
    s.paused=false;
    p.hair[1]=20;
    pad.r2=50; assert(!trigger_held(&s,&p,pad));
    pad.r2=51; assert(trigger_held(&s,&p,pad));
    trigger_output(&s,&pad,true);
    assert(pad.r2==255 && pad.buttons==(R1_MASK|R2_MASK));
    p.map[7]=0;
    out=transform(pad,&p,0);
    assert(out.buttons==(R1_MASK|1) && !out.r2);
    trigger_output(&s,&pad,false);
    assert(!pad.r2 && pad.buttons==R1_MASK);
    s.hz=0; pad.r2=47;
    trigger_output(&s,&pad,false);
    assert(pad.r2==47);
    puts("PASS R2 shortcut, pressure tail, source switch, hair trigger, remap and analog passthrough");
}
static void test_options(void) {
    profile_t p=DEFAULT_PROFILE;
    for(unsigned v=0;v<=255;v++){
        p.options=v;
        p.turbo=8;
        assert(valid_profile(&p)==((v&3)!=3 && (v&12)!=12));
        p.turbo=0;
        assert(valid_profile(&p)==(!(v&3) && (v&12)!=12));
    }
    pad_t raw=NEUTRAL,anchor=NEUTRAL;
    p.options=2<<RIGHT_SHIFT;
    raw.x=raw.rx=170; stabilize(&raw,&anchor,&p);
    raw.x=raw.rx=172; stabilize(&raw,&anchor,&p);
    assert(raw.x==172 && raw.rx==170);
    raw.rx=173; stabilize(&raw,&anchor,&p); assert(raw.rx==173);
    for(int i=0;i<256;i++) assert(stabilize_axis(i,128,0)==i);
    assert(stabilize_axis(128,127,3)==128 && stabilize_axis(0,2,3)==0 && stabilize_axis(255,253,3)==255);
    p.strong=80;
    for (int i=1;i<=2;i++) {
        p.options=i<<AIM_SHIFT;
        raw.buttons=(i==1?16:64);
        assert(tune_motors(0xff01,&p,raw)==0x6600);
        assert(!tune_motors(0,&p,raw));
        raw.buttons^=80;
        assert(tune_motors(0xff01,&p,raw)==0xcc01);
    }
    puts("PASS option encoding, independent stick anchors, slow sweep, endpoints, L1/L2 motor attenuation");
}
static void test_slots(void) {
    turbo_switch_t s={.slots=true};
    pad_t ps=NEUTRAL, right=NEUTRAL, p;
    ps.buttons=right.buttons=PS_MASK; right.hat=2;
    turbo_report(&s,right,0); // wake hold consumes without switching
    assert(!s.cycle && turbo_source(&s,right).hat==8);
    turbo_report(&s,NEUTRAL,0);
    for (int hat=2;hat<=6;hat+=4) {
        right.hat=hat;
        turbo_report(&s,ps,0);
        assert(turbo_source(&s,right).hat==8 && !s.cycle); // early
        turbo_report(&s,right,0);
        assert(s.cycle==(hat==2?1:-1));
        turbo_report(&s,right,0);
        assert(!s.cycle);
        p=right; p.buttons=0; // PS released first
        turbo_report(&s,p,0);
        assert(turbo_source(&s,p).hat==8 && !turbo_source(&s,p).buttons);
        turbo_report(&s,NEUTRAL,0);
        assert(!s.ps_tap);
        turbo_report(&s,p,0);
        assert(turbo_source(&s,p).hat==hat);
        turbo_report(&s,NEUTRAL,0);
    }
    // Without Turbo its own combinations still reach the game.
    p=ps; p.buttons|=R1_MASK; p.hat=0;
    turbo_report(&s,ps,0);
    turbo_report(&s,p,0);
    assert(turbo_source(&s,p).buttons==R1_MASK && turbo_source(&s,p).hat==0 && !s.paused);
    // With one slot, left and right belong to the game even with Turbo.
    s=(turbo_switch_t){.hz=8,.armed=true};
    turbo_report(&s,ps,0);
    turbo_report(&s,right,0);
    assert(!s.cycle && turbo_source(&s,right).hat==right.hat);
    s=(turbo_switch_t){0};
    assert(!shortcut_active(&s));
    puts("PASS PS+Left/Right once per press, wake, early, release order, single slot and Turbo off");
}
static void test_valid_extra(void) {
    profile_t p=DEFAULT_PROFILE;
    const extra_t ok=DEFAULT_EXTRA;
    assert(valid_extra(&p,&ok));
#define CHECK(want,change) do { extra_t e=ok; change; assert(valid_extra(&p,&e)==(want)); } while (0)
    for (int i=0;i<16;i++) {
        bool allowed=i<6 || (i>=8 && i<12);
        CHECK(allowed,e.toggles[i/8]=1u<<(i%8));
        CHECK(allowed,e.shift=i);
        CHECK(false,e.layer[i]=17);
        CHECK(true,e.layer[i]=16);
    }
    CHECK(false,e.shift=17);
    CHECK(false,e.shift=4;e.toggles[0]=16);
    CHECK(true,e.shift=4;e.toggles[0]=32);
    CHECK(false,e.notify=2);
    CHECK(true,e.stage[0]=1);
    CHECK(false,e.stage[0]=101);
    CHECK(false,e.action[0]=16);
    CHECK(false,e.reset[0]=1); // no hair trigger
    CHECK(false,e.low[1]=128);
    CHECK(false,e.high[2]=128);
    p.hair[0]=p.hair[1]=20;
    CHECK(false,e.stage[0]=20);
    CHECK(true,e.stage[0]=21;e.reset[0]=100);
    CHECK(false,e.reset[0]=101);
    p.turbo=8;
    CHECK(false,e.toggles[0]=32);
    CHECK(false,e.shift=5);
    CHECK(true,e.toggles[0]=16;e.stage[1]=50;e.reset[1]=10);
    p.turbo=TURBO_R2|8;
    CHECK(true,e.toggles[0]=32;e.stage[0]=50;e.reset[0]=10);
    CHECK(false,e.stage[1]=50);
    CHECK(false,e.reset[1]=10);
    p.turbo=TURBO_R2; // selected but off
    CHECK(true,e.stage[1]=50;e.reset[1]=10);
#undef CHECK
    puts("PASS action limits and conflicts with shift, hair triggers, R1 Turbo and R2 Turbo");
}
static pad_t act(actions_t *a,const profile_t *p,const extra_t *e,pad_t raw) {
    actions_report(a,p,e,raw);
    pad_t out=actions_output(a,p,e,actions_source(a,e,raw),0);
    actions_report(a,p,e,raw); // the complete copy of an early report
    pad_t again=actions_output(a,p,e,actions_source(a,e,raw),0);
    assert(!memcmp(&out,&again,sizeof(out)));
    return out;
}
static void test_actions(void) {
    profile_t p=DEFAULT_PROFILE;
    extra_t e=DEFAULT_EXTRA;
    actions_t a=ACTIONS_RESET;
    pad_t raw=NEUTRAL, out;
    for (int i=0;i<256;i++) {
        raw=(pad_t){i,255-i,i,i/2,i,255-i,i%9,i*31&8191};
        out=act(&a,&p,&e,raw);
        assert(!memcmp(&raw,&out,sizeof(raw)));
    }
    // A button held across a reset cannot latch until pressed again.
    e.toggles[0]=1; e.shift=4; e.layer[0]=9; e.layer[1]=13;
    a=ACTIONS_RESET; raw=NEUTRAL; raw.buttons=1;
    assert(!act(&a,&p,&e,raw).buttons);
    assert(!act(&a,&p,&e,NEUTRAL).buttons);
    assert(act(&a,&p,&e,raw).buttons==1);
    assert(act(&a,&p,&e,NEUTRAL).buttons==1 && a.latched==1);
    raw.buttons=16|2; // the layer applies to latches, and L1 is consumed
    out=act(&a,&p,&e,raw);
    assert(a.shifted && out.buttons==512 && out.hat==2);
    raw.buttons=2;
    out=act(&a,&p,&e,raw);
    assert(!a.shifted && out.buttons==3 && out.hat==8);
    raw.buttons=1;
    assert(!act(&a,&p,&e,raw).buttons && !a.latched);
    e=DEFAULT_EXTRA; e.toggles[0]=16; p.options=1<<AIM_SHIFT;
    a=ACTIONS_RESET; act(&a,&p,&e,NEUTRAL);
    raw.buttons=16;
    act(&a,&p,&e,raw); act(&a,&p,&e,NEUTRAL);
    assert(tune_motors(0x8001,&p,with_toggles(&a,&e,NEUTRAL))==0x4000);
    act(&a,&p,&e,raw);
    assert(tune_motors(0x8001,&p,with_toggles(&a,&e,raw))==0x8001);
    p.options=0;
    // Stage 2 adds to the base output at the physical threshold.
    e=DEFAULT_EXTRA; e.stage[1]=80; e.action[1]=6; a=ACTIONS_RESET; raw=NEUTRAL;
    raw.r2=203; raw.buttons=R2_MASK;
    out=act(&a,&p,&e,raw); assert(out.r2==203 && !out.l2 && out.buttons==R2_MASK);
    raw.r2=204;
    out=act(&a,&p,&e,raw); assert(out.r2==204 && out.l2==255 && out.buttons==(64|R2_MASK));
    e.action[1]=12;
    raw.hat=2; out=act(&a,&p,&e,raw); assert(out.hat==1);
    // Adaptive reset: hair 51, travel 51. Stage 2 ignores the reset.
    p.hair[0]=20; e=DEFAULT_EXTRA; e.reset[0]=20; e.stage[0]=60; e.action[0]=2;
    a=ACTIONS_RESET; raw=NEUTRAL;
    static const struct { uint8_t v; bool down; } travel[]={
        {50,0},{51,1},{255,1},{205,1},{204,0},{180,0},{230,0},{231,1},{240,1},{190,1},
        {189,0},{60,0},{110,0},{111,1},{61,1},{60,0},{50,0},{51,1},{0,0}};
    for (size_t i=0;i<sizeof(travel)/sizeof(*travel);i++) {
        raw.l2=travel[i].v; raw.buttons=raw.l2?64:0;
        out=act(&a,&p,&e,raw);
        assert(out.l2==(travel[i].down?255:0) && !!(out.buttons&64)==travel[i].down);
        assert(!!(out.buttons&4)==(raw.l2>=153));
    }
    // Reset must not interrupt gyro aim while L2 is physically held.
    p.aim=1; raw.l2=200; raw.buttons=64; act(&a,&p,&e,raw);
    raw.l2=100; act(&a,&p,&e,raw);
    assert(!a.trigger[0].down);
    assert(actions_output(&a,&p,&e,actions_source(&a,&e,raw),-1440).rx==255);
    // Every valid calibration maps its three points exactly and in order.
    for (int c=1;c<255;c++) for (int low=0;low<c;low+=7) for (int high=255;high>c;high-=7) {
        assert(calibrate_axis(low,low,c,high)==0 && calibrate_axis(c,low,c,high)==128 && calibrate_axis(high,low,c,high)==255);
        for (int v=1;v<256;v++) assert(calibrate_axis(v,low,c,high)>=calibrate_axis(v-1,low,c,high));
    }
    puts("PASS transparent extras, toggles, shift layer, trigger stages, adaptive reset, gyro hold and calibration");
}
int main(void) {
    test_slots(); test_valid_extra(); test_actions();
    test_rate(); test_burst(); test_options(); test_r2();
    test_switch();
    test_repeat();
    test_varied();
    profile_t p=DEFAULT_PROFILE;
    pad_t a=NEUTRAL;
    for (int i=0;i<256;i++) {
        a.x=a.ry=i; a.l2=i; a.r2=255-i; a.buttons=i*31; a.hat=i%9;
        pad_t b=transform(a,&p,3000);
        assert(!memcmp(&a,&b,sizeof(a)));
    }
    assert(valid_profile(&p));
    a=NEUTRAL; a.rx=131; p.dead[1]=5;
    assert(transform(a,&p,0).rx==128);
    a=NEUTRAL; p.anti[1]=50; p.dead[1]=0;
    assert(transform(a,&p,0).rx==128 && transform(a,&p,0).ry==128);
    p.dead[1]=5; p.anti[1]=0;
    a.rx=192;
    p.curve[1]=1; int slow=transform(a,&p,0).rx;
    p.curve[1]=2; int fast=transform(a,&p,0).rx;
    assert(slow<192 && fast>192);
    p.anti[1]=50;
    assert(transform(a,&p,0).rx>fast);
    a.rx=64; a.ry=128;
    assert(transform(a,&p,0).rx<64);
    p=DEFAULT_PROFILE;
    p.aim=1; a=NEUTRAL;
    assert(transform(a,&p,1440).rx==128);
    a.l2=1;
    assert(transform(a,&p,-1440).rx==255);
    p.invert=1;
    assert(transform(a,&p,1440).rx==255);
    p.hair[1]=20;
    a.r2=50;
    assert(!transform(a,&p,0).r2);
    a.r2=51;
    pad_t b=transform(a,&p,0);
    assert(b.r2==255 && (b.buttons&128));
    p.map[7]=13;
    b=transform(a,&p,0);
    assert(!b.r2 && b.hat==2);
    p.map[0]=6;
    a.buttons=1;
    assert(transform(a,&p,0).l2==255);
    p.strong=50; p.weak=0;
    assert(tune_motors(0x8001,&p,NEUTRAL)==0x4000);
    p.map[3]=17; assert(!valid_profile(&p));
    // With non-contracted arithmetic, X is just above -0.5. Subtracting
    // 0.5 before truncation would turn this into an unwanted left input.
    p=DEFAULT_PROFILE; p.dead[0]=93; p.anti[0]=2;
    a=NEUTRAL; a.x=106; a.y=11;
    assert(transform(a,&p,0).x==128);
    p=DEFAULT_PROFILE; p.dead[0]=100; assert(!valid_profile(&p));
    puts("PASS transparent defaults, radial tuning, hair triggers, remap, yaw, motors, invalid settings");
}
