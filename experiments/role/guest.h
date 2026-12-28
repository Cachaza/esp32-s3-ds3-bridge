// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string.h>
#include "bt_br/bt_bb.h"
#include "spp_packet.h"
#include "bt_br/bt_rx.h"

// Controlled two-board fixture. Address 1 belongs to the real DS3.
// Address 2 starts with an already configured HID interrupt channel.
// A private one-slot clock announcement precedes actual hopping traffic.
enum { GUEST_ADDR=2, GUEST_PERIOD=22500/(2*BT_SLOT_US),
       GUEST_ACQUIRE=2000000/(2*BT_SLOT_US), // two seconds for startup
       GUEST_FRAMES=800*GUEST_PERIOD, // 18 s, nine air bench windows
       GUEST_ROTATION=3, // pad, guest, restage. Divides both 9-frame halves.
       GUEST_SCAN=6016, // driver's full one-slot capture
       GUEST_MASK=0xfffffff };
static inline size_t guest_beacon(unsigned lap,unsigned uap,uint32_t c,uint8_t *bits) {
    struct bt_header h={.lt_addr=GUEST_ADDR,.type=BT_TYPE_DH1,.flow=1};
    uint8_t data[]={'S','3',c,c>>8,c>>16,c>>24};
    return bt_encode_packet(lap,uap,0,&h,NULL,2,data,sizeof data,bits);
}

// A valid HEC and CRC, receiver address, fixture marker and central clock
// phase are all required before the emulator follows a clock.
static inline bool guest_sync(struct packet *p,const uint32_t *words,const uint8_t *ac,
                              unsigned lap,unsigned uap,unsigned *clock,int *edge) {
    struct bt_rx_detect d;
    bt_rx_scan_fast(words,GUEST_SCAN,lap,&d);
    if (!d.found || d.errors>5) return false;
    int start=(int)d.sample-4*SPS-LEAD_SAMPLES+SPS/2;
    if (start<0 || (start&3) || start>GUEST_SCAN-HEAD_SAMPLES) return false;
    memset(p->raw,0,sizeof p->raw);
    packet_begin(p,ac,GUEST_ADDR,uap,0);
    packet_feed(p,words+start,0,GUEST_SCAN-start);
    uint8_t llid,*data;
    size_t n;
    if (!p->found || p->h.type!=BT_TYPE_DH1 || !packet_payload(p,&llid,&data,&n) ||
        llid!=2 || n!=6 || data[0]!='S' || data[1]!='3') return false;
    uint32_t c=data[2]|data[3]<<8|data[4]<<16|(uint32_t)data[5]<<24;
    if ((c&3) || c>GUEST_MASK) return false;
    *clock=c;
    *edge=start+LEAD_SAMPLES+p->shift;
    return true;
}

// Player number and sample ID on both halves catch crossed fragments.
// A report is an L2CAP header, HID transaction and 49-byte input.
static inline void guest_report(uint8_t raw[54],uint8_t id) {
    const uint8_t report[54]={50,0,65,0,0xa1,1,[8]=8,[11]=id,[12]=128,[13]=128,[14]=128,
                              [52]=id,[53]=GUEST_ADDR};
    memcpy(raw,report,sizeof report);
}
// The emulator starts a report every 18 frames, even if a retry delayed
// its predecessor. Anchor to the first half, never to the last retry.
// Keep polling through the final ACK until a NULL confirms the idle gap.
struct guest_schedule {
    uint64_t due;
    bool idle;
};
static inline bool guest_due(const struct guest_schedule *q,uint64_t frame) {
    return !q->idle || frame>=q->due;
}
static inline void guest_started(struct guest_schedule *q,uint64_t frame) {
    q->idle=false;
    q->due=(q->due ? q->due : frame)+GUEST_PERIOD;
}
struct guest_sink {
    bool ack,half,seen;
    unsigned seq,reports,invalid,duplicates;
};
static inline void guest_accept(struct guest_sink *s,struct bt_header h,uint8_t llid,
                                const uint8_t *data,size_t n) {
    if (h.lt_addr!=GUEST_ADDR || h.type!=BT_TYPE_DH1) return;
    if (s->seen && s->seq==h.seqn) { s->ack=true; s->duplicates++; return; }
    uint8_t expected[54];
    guest_report(expected,s->reports);
    if (n!=27 || llid!=(s->half?1:2) || memcmp(data,expected+(s->half?27:0),27)) {
        s->invalid++;
        s->ack=false;
        return;
    }
    s->seen=s->ack=true;
    s->seq=h.seqn;
    if (s->half) s->reports++;
    s->half=!s->half;
}
