// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include <assert.h>
#include "links.h"
#include "trace.h"
#include "timing.h"

uint32_t trace[TRACE_COUNT];
radio_time_t pending_radio;
static air_link host[4],pad[4];

static bool exchange(air_link *tx,air_link *rx,bool emulator,unsigned frame,bool losses) {
    struct bt_header h;
    const struct bt_acl *a=air_head(tx,&h,emulator);
    tx->sent=a!=NULL;
    if (losses && frame%31==1) return false; // lost header
    air_accept(rx,!emulator,h,!losses || frame%17!=3,a?a->llid:0,
               a?a->data:NULL,a?a->len:0);
    return true;
}
static void run(int n,unsigned period,bool losses) {
    sched_t s;
    sched_init(&s);
    for (int i=0;i<n;i++) {
        air_init(&host[i],i+1,false,period);
        air_init(&pad[i],i+1,true,period);
    }
    for (unsigned f=0;f<RUN_FRAMES;f++) {
        if (!(f%JOIN_FRAMES) && f/JOIN_FRAMES<(unsigned)n) assert(sched_connect(&s,f/JOIN_FRAMES,f));
        int i=sched_next(&s,f);
        if (i<0) continue;
        air_link *h=host+i,*p=pad+i;
        h->frame=p->frame=f;
        bool heard=exchange(h,p,false,f,losses);
        if (heard) {
            air_generate(p,f);
            heard=exchange(p,h,true,f+1,losses);
        }
        if (!heard) h->ack=false;
        assert(sched_report(&s,heard?SCHED_HEARD:SCHED_SILENT)==SCHED_NONE);
    }
    for (int i=0;i<n;i++) {
        air_link *h=host+i,*p=pad+i;
        assert(h->host.open && h->host.led_confirmed && p->enabled && p->led);
        assert(!h->invalid && !p->invalid && h->reports && h->reports+1>=p->generated);
        assert(h->pad.buttons==(1<<i));
        if (!losses && period==NORMAL_FRAMES) assert(!p->missed);
        printf(" %u",h->reports);
    }
    puts(" OK");
}
static void led_turn(void) {
    air_link link;
    air_init(&link,3,true,NORMAL_FRAMES);
    unsigned queued=link.host.count;
    struct bt_header in={.lt_addr=3,.type=BT_TYPE_DH1,.seqn=1},out;
    uint8_t led[27]={37,0,80,0,0x52,1};
    air_accept(&link,true,in,true,2,led,sizeof led);
    assert(!air_head(&link,&out,true) && out.type==BT_TYPE_NULL && out.arqn);
    assert(link.host.count==queued);
    in.type=BT_TYPE_POLL;
    air_accept(&link,true,in,true,0,NULL,0);
    assert(air_head(&link,&out,true) && out.type==BT_TYPE_DH1 && out.seqn==1);
}
static void pressure(void) {
    air_link link;
    air_init(&link,1,true,NORMAL_FRAMES);
    link.host.count=0;
    link.enabled=true;
    air_generate(&link,0);
    assert(link.generated==1 && link.host.count==2);
    // A retry is still in flight at the next source deadline.
    air_generate(&link,NORMAL_FRAMES);
    assert(link.generated==1 && link.host.count==2);
    bt_host_ack(&link.host);
    bt_host_ack(&link.host);
    air_generate(&link,NORMAL_FRAMES+SCHED_LINKS);
    assert(link.generated==2 && !link.missed && link.due==2*NORMAL_FRAMES);
    // If blocked across two deadlines, only the newer sample survives.
    air_generate(&link,3*NORMAL_FRAMES);
    bt_host_ack(&link.host);
    bt_host_ack(&link.host);
    air_generate(&link,3*NORMAL_FRAMES+SCHED_LINKS);
    assert(link.generated==3 && link.missed==1 && link.due==4*NORMAL_FRAMES);
}
int main(void) {
    pressure();
    led_turn();
    SET(COMPLETE_ONLY,1);
    for (int n=1;n<=4;n*=2) {
        run(n,NORMAL_FRAMES,false);
        run(n,FAST_FRAMES,true);
    }
}
