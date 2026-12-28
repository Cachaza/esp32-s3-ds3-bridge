// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ds4.h"
#include "pattern.h"

static bool neutral(pad_t p) { pad_t n=NEUTRAL; return !memcmp(&p,&n,sizeof(p)); }
int main(void) {
    int alone[2]={0}, both=0;
    for (uint32_t t=0;t<=PATTERN_MS+100;t++) {
        pad_t a=pattern_pad(0,2,t), b=pattern_pad(1,2,t);
        // Each pad owns separate controls, in the bytes the host receives.
        ds4_t ra=ds4_encode(a,0), rb=ds4_encode(b,0);
        assert(ra.rx==128 && ra.ry==128 && ra.y==128 && ra.face_hat==8 && !(ra.buttons&~1) && !ra.l2 && !ra.r2 && !ra.ps_counter);
        assert(rb.x==128 && rb.ry==128 && rb.y==128 && rb.face_hat==8 && !(rb.buttons&~2) && !rb.l2 && !rb.r2 && !rb.ps_counter);
        assert((ra.x!=128)==(ra.buttons==1) && (rb.rx!=128)==(rb.buttons==2));
        if (t<1000 || t>=11000) assert(neutral(a) && neutral(b));
        if (neutral(a) && !neutral(b)) alone[1]++;
        if (!neutral(a) && neutral(b)) alone[0]++;
        if (!neutral(a) && !neutral(b)) both++;
    }
    assert(alone[0]==3000 && alone[1]==3000 && both==4000);
    puts("PASS pads move alone, then together, without sharing a control");

    for (unsigned t=0;t<PATTERN_MS;t++) {
        for (int i=0;i<4;i++) {
            pad_t p=pattern_pad(i,4,t);
            uint8_t axes[]={p.x,p.rx,p.y,p.ry};
            bool on=(t>=7000 && t<11000) || (t>=1000 && t<7000 && (t-1000)/1500==(unsigned)i);
            for (int j=0;j<4;j++) assert((axes[j]!=128)==(on && i==j));
            assert(p.buttons==(on ? 1u<<(4+(i&1)) : 0));
        }
    }
    puts("PASS four separate axes, solo and simultaneous windows");
    button_t b={0};
    // Held since startup, then released: no action.
    for (uint32_t t=0;t<3000;t++) assert(button_step(&b,true,t)==NO_PRESS);
    assert(button_step(&b,false,3000)==NO_PRESS);
    // Bounce, tap and hold, across the 32-bit wrap.
    uint32_t t=UINT32_MAX-500;
    assert(button_step(&b,true,t)==NO_PRESS && button_step(&b,false,t+49)==NO_PRESS);
    assert(button_step(&b,true,t+100)==NO_PRESS && button_step(&b,false,t+200)==TAP);
    int holds=0;
    for (uint32_t i=0;i<3000;i++) {
        press_t p=button_step(&b,true,t+300+i);
        assert(p!=TAP);
        if (p==HOLD) { holds++; assert(i==HOLD_MS); }
    }
    assert(holds==1 && button_step(&b,false,t+3300)==NO_PRESS);
    puts("PASS BOOT arming, bounce, tap, one hold and clock wrap");
}
