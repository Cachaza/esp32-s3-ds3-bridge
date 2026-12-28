// SPDX-License-Identifier: AGPL-3.0-or-later
// Included only in the serial lab. The guest has its own decoder and
// reassembly state. It cannot consume the real pad's queue or timestamps.
#pragma once
#include "guest.h"
static struct {
    struct guest_sink sink;
    struct guest_schedule schedule;
    struct packet rx;
    uint8_t bits[400];
    unsigned start,turns;
    bool heard;
} guest;

static size_t guest_feed(void *ctx,const uint32_t *words,size_t from,size_t n) {
    struct role_window *w=ctx;
    if (!from) {
        struct bt_rx_detect d;
        bt_rx_scan_fast(words,128*SPS,w->lap,&d);
        w->start=LEAD_SAMPLES;
        if (d.found && d.errors<=5) {
            int shift=(int)d.sample-4*SPS-2*LEAD_SAMPLES+SPS/2;
            if (shift>=-LEAD_SAMPLES && shift<=LEAD_SAMPLES && !(shift&3)) w->start+=shift;
        }
    }
    unsigned off=w->start;
    size_t need=from ? packet_feed(&guest.rx,words,from-off,n)
                     : packet_feed(&guest.rx,words+off,0,n-off);
    if (!guest.rx.found || guest.rx.h.type!=BT_TYPE_DH1) return 0;
    return need ? need+off : 0;
}

// Spend one of two free frames on LT_ADDR 2. Leave the other for
// rebuilding the real poll. No guest operation can move the DS3 clock.
static int guest_turn(const struct bt_fhs *net,const uint8_t *ac,uint64_t at,uint32_t c) {
    unsigned lap=net->lap,uap=net->uap;
    guest.schedule.idle=false;
    bool beacon=!guest.heard && !(guest.turns++%2);
    struct bt_header h={.lt_addr=GUEST_ADDR,.flow=1,.type=BT_TYPE_POLL,.arqn=guest.sink.ack};
    size_t n=beacon ? guest_beacon(lap,uap,c,guest.bits)
                    : bt_encode_packet(lap,uap,(c>>1)&63,&h,NULL,0,NULL,0,guest.bits);
    int rc=radio_stage(guest.bits,n,role_mhz(net,beacon?0:c));
    if (rc) return rc;
    if (radio_now()+RADIO_LEAD_US*US>at) { COUNT(GUEST_LATE); return 0; }
    radio_gain(SCAN_GAIN);
    rc=radio_send(at,role_mhz(net,c+2));
    if (rc==-ETIME) { COUNT(GUEST_LATE); return 0; }
    if (rc) return rc;
    if (beacon) { COUNT(GUEST_BEACONS); return 0; }
    COUNT(GUEST_POLLS);
    struct packet *p=&guest.rx;
    packet_begin(p,ac,GUEST_ADDR,uap,((c+2)>>1)&63);
    memset(p->raw,0,sizeof p->raw);
    struct role_window w={.lap=lap};
    uint64_t t0;
    rc=radio_stream(false,HEAD_SAMPLES+2*LEAD_SAMPLES,
        at+SLOT-2*LEAD_SAMPLES*RADIO_SAMPLE,&t0,NULL,guest_feed,&w);
    if (rc && rc!=-ETIMEDOUT) return rc;
    if (rc || !p->found) { guest.sink.ack=false; return 0; }
    if (p->h.type!=BT_TYPE_DH1 && p->h.type!=BT_TYPE_NULL) return 0;
    guest.heard=true;
    COUNT(GUEST_RX);
    if (p->h.type==BT_TYPE_NULL) {
        // Even if the first NULL was lost, a fresh NULL confirms
        // this emulator has no pending payload. Keep ARQN independent.
        guest.schedule.idle=!guest.sink.half;
        return 0;
    }
    uint8_t llid,*data;
    size_t size;
    if (!packet_payload(p,&llid,&data,&size)) {
        guest.sink.ack=false;
        COUNT(GUEST_CRC);
        return 0;
    }
    bool half=guest.sink.half;
    guest_accept(&guest.sink,p->h,llid,data,size);
    if (!half && guest.sink.half) guest_started(&guest.schedule,at/FRAME);
    SET(GUEST_REPORTS,guest.sink.reports);
    SET(GUEST_INVALID,guest.sink.invalid);
    SET(GUEST_DUP,guest.sink.duplicates);
    return 0;
}
