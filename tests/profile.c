#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "profile.h"
int main(void) {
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
    assert(tune_motors(0x8001,&p)==0x4000);
    p.map[3]=17; assert(!valid_profile(&p));
    // With non-contracted arithmetic, X is just above -0.5. Subtracting
    // 0.5 before truncation would turn this into an unwanted left input.
    p=DEFAULT_PROFILE; p.dead[0]=93; p.anti[0]=2;
    a=NEUTRAL; a.x=106; a.y=11;
    assert(transform(a,&p,0).x==128);
    p=DEFAULT_PROFILE; p.dead[0]=100; assert(!valid_profile(&p));
    puts("PASS transparent defaults, radial tuning, hair triggers, remap, yaw, motors, invalid settings");
}
