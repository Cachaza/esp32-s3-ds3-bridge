#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "profile.h"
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
    turbo_switch_t s={0};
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
int main(void) {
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
