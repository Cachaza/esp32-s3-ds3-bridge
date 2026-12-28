// SPDX-License-Identifier: AGPL-3.0-or-later
// Host integration test. Start after HID setup, alternate fragments across
// links, then replace one player while everyone else has an incomplete SDU.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "scheduler.h"
#include "bt_br/bt_host.h"
#include "ds4.h"
#include "trace.h"
#include "timing.h"

uint32_t trace[TRACE_COUNT];
radio_time_t pending_radio;
struct player {
    struct bt_host h;
    uint8_t sequence;
    ds4_t usb;
    uint8_t end_marker;
};
static struct player players[SCHED_LINKS];
static size_t room(void *ctx) { return 49; }
static void receive(void *ctx,const uint8_t *p,size_t n) {
    struct player *link=ctx;
    pad_t pad;
    assert(map_ds3(&pad,p,n));
    link->usb=ds4_encode(pad,link->sequence++);
    link->end_marker=p[48];
}
static void connect_player(sched_t *s,unsigned id,uint32_t now) {
    assert(sched_connect(s,id,now));
    struct player *p=&players[id];
    *p=(struct player){.h={.open=true,.led_sent=true,.ctx=p,.rx_space=room,.rx_data=receive},
                       .usb=ds4_encode(NEUTRAL,0)};
}
static void interleave(unsigned count) {
    sched_t s;
    sched_init(&s);
    for (unsigned i=0;i<count;i++) connect_player(&s,i,0);
    for (unsigned frame=0;frame<4*count;frame++) {
        unsigned i=sched_next(&s,frame);
        assert(i==frame%count);
        unsigned round=frame/count;
        struct player *p=&players[i];
        // Every player uses the same interrupt CID. The stick and button
        // travel in fragment one. The final marker travels in fragment two.
        uint8_t raw[54]={50,0,65,0,0xa1,1,[8]=4u<<(i%2),[11]=32+i+round/2,
                         [12]=128,[13]=128,[14]=128,[53]=0xa0+i};
        if (!(round&1)) {
            assert(bt_host_receive(&p->h,2,raw,27));
            assert(p->h.used==27);
        } else {
            bool orphan=round==1 && i==0;
            assert(bt_host_receive(&p->h,1,raw+27,27)==!orphan);
            assert(!p->h.used);
            if (!orphan) {
                assert(p->usb.x==raw[11] && p->usb.buttons==(1u<<(i%2)));
                assert(p->end_marker==raw[53] && p->usb.ps_counter==4*(p->sequence-1));
            } else assert(!p->sequence && p->usb.x==128);
        }
        assert(sched_report(&s,SCHED_HEARD)==SCHED_NONE);
        if (frame==count-1) {
            assert(sched_disconnect(&s,0));
            connect_player(&s,0,frame+1);
        }
    }
    for (unsigned i=0;i<count;i++) assert(players[i].sequence==(i?2:1));
    printf("PASS %u interleaved DS3 streams to DS4 reports, player replacement and orphan rejection\n",count);
}
int main(void) {
    interleave(2);
    interleave(4);
}
