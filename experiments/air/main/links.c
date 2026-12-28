// SPDX-License-Identifier: AGPL-3.0-or-later
#include "links.h"
#include <string.h>

static size_t space(void *ctx) { (void)ctx; return 49; }

static void receive(void *ctx,const uint8_t *p,size_t n) {
    air_link *l=ctx;
    pad_t pad;
    // The first fragment has the player button and moving stick. The
    // tail repeats both tags, catching swapped players and stale halves.
    if (!map_ds3(&pad,p,n) || p[48]!=l->address || p[47]!=pad.x ||
        pad.buttons!=(1u<<(l->address+3)) || pad.x!=(uint8_t)l->reports) {
        l->invalid++;
        return;
    }
    unsigned sample=p[10]+256u*p[11];
    if (sample>l->frame) { l->invalid++; return; }
    unsigned age=l->frame-sample;
    l->age_sum+=age;
    if (age>l->age_max) l->age_max=age;
    l->pad=ds4_encode(pad,l->reports);
    if (!l->reports) l->first=l->frame;
    l->final=l->frame;
    l->reports++;
}

void air_init(air_link *l,unsigned address,bool emulator,unsigned period) {
    memset(l,0,sizeof *l);
    l->address=address;
    l->seq=1;
    l->period=period;
    l->host.rx_space=space;
    l->host.rx_data=receive;
    l->host.ctx=l;
    if (!emulator) return;
    // Deterministic peer fixture from the role-switch test. The bridge
    // assigns CIDs 64/65 and config IDs 1/2 separately on each link.
    static const uint8_t setup[][14]={
        {8,0,1,0,2,1,4,0,0x11,0,80,0},
        {8,0,1,0,2,2,4,0,0x13,0,81,0},
        {8,0,1,0,4,3,4,0,64,0,0,0},
        {10,0,1,0,5,1,6,0,64,0,0,0,0,0},
        {8,0,1,0,4,4,4,0,65,0,0,0},
        {10,0,1,0,5,2,6,0,65,0,0,0,0,0}
    };
    for (unsigned i=0;i<sizeof setup/sizeof *setup;i++)
        if (!bt_host_queue(&l->host,2,setup[i],setup[i][0]+4)) l->invalid++;
}

void air_generate(air_link *l,unsigned frame) {
    if (!l->enabled || frame<l->due) return;
    while (frame>=l->due+l->period) { l->missed++; l->due+=l->period; }
    // Retain the newest due sample until the first available turn.
    // Older untransmitted samples expire at the next source deadline.
    if (l->host.count) {
        const struct bt_acl *head=&l->host.queue[l->host.head];
        // Allow exactly one pending HID handshake ahead of the next input.
        if (l->host.count!=1 || head->llid!=2 || head->len!=5 || head->data[2]!=64) {
            return;
        }
    }
    uint8_t raw[54]={50,0,65,0,0xa1,1,[8]=1u<<((l->address+1)%4),
        [11]=l->generated,[12]=128,[13]=128,[14]=128,
        [15]=l->due,[16]=l->due>>8,[52]=l->generated,[53]=l->address};
    l->due+=l->period;
    if (bt_host_queue(&l->host,2,raw,sizeof raw)) l->generated++;
    else l->invalid++;
}

const struct bt_acl *air_head(air_link *l,struct bt_header *h,bool emulator) {
    struct bt_host *b=&l->host;
    // A full DH1 followed immediately by another full DH1 exhausted
    // the emulator's 112 us TX lead during the LED exchange. Send a
    // NULL carrying ARQN now. Keep the payload for the next POLL.
    bool data=b->count && !(emulator && l->reply_only);
    *h=(struct bt_header){.flow=1,.lt_addr=l->address,.arqn=l->ack,
        .seqn=l->seq,.type=data?BT_TYPE_DH1:emulator?BT_TYPE_NULL:BT_TYPE_POLL};
    return data ? &b->queue[b->head] : NULL;
}

static void peer_output(air_link *l,uint8_t llid,const uint8_t *p,size_t n) {
    struct bt_host *h=&l->host;
    if (llid==2) h->used=0;
    else if (llid!=1 || !h->used) { l->invalid++; return; }
    if (n>sizeof(h->rx)-h->used) { l->invalid++; h->used=0; return; }
    memcpy(h->rx+h->used,p,n);
    h->used+=n;
    if (h->used<4 || h->used<4u+h->rx[0]+256u*h->rx[1]) return;
    static const uint8_t enable[]={6,0,80,0,0x53,0xf4,0x42,3,0,0};
    static const uint8_t ok[]={1,0,64,0,0};
    if (h->used==sizeof enable && !memcmp(h->rx,enable,sizeof enable)) {
        l->enabled=true;
        l->start=l->frame;
        l->due=l->frame+l->period;
        if (!bt_host_queue(h,2,ok,sizeof ok)) l->invalid++;
    } else if (h->used==41 && h->rx[2]==80 && h->rx[4]==0x52) {
        l->led=true;
        if (!bt_host_queue(h,2,ok,sizeof ok)) l->invalid++;
    }
    h->used=0;
}

// A baseband ACK belongs to this link's last transmitted payload even
// when the reverse payload is corrupt. Never consume a duplicate twice.
void air_accept(air_link *l,bool emulator,struct bt_header h,bool valid,
                uint8_t llid,const uint8_t *data,size_t size) {
    if (h.lt_addr!=l->address) return;
    l->rx++;
    l->reply_only=emulator && h.type==BT_TYPE_DH1 && (!valid || size==BT_HOST_MTU);
    if (l->sent) {
        if (h.arqn) { bt_host_ack(&l->host); l->seq^=1; }
        else l->retries++;
        l->sent=false;
    }
    if (h.type==BT_TYPE_NULL || h.type==BT_TYPE_POLL) return;
    l->ack=valid && h.type==BT_TYPE_DH1 && size && size<=BT_HOST_MTU && (llid==1 || llid==2);
    if (!l->ack) { l->bad++; return; }
    if (l->have_last && l->last==h.seqn) { l->dup++; return; }
    l->last=h.seqn;
    l->have_last=true;
    if (emulator) peer_output(l,llid,data,size);
    else if (!bt_host_receive(&l->host,llid,data,size)) l->invalid++;
}
