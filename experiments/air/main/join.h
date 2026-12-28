// SPDX-License-Identifier: AGPL-3.0-or-later
// A second, preconfigured interrupt channel on the real DS3's clock.
// No transmission until a valid fixture announcement and an addressed
// POLL on the announced sequence are both received.
#include "../../role/guest.h"
static int join_trial(void) {
    bt_id_packet(lap,ac);
    links[0].address=GUEST_ADDR;
    radio_gain(GAIN);
    int rc=radio_tune(mhz(0));
    if (rc) return rc;
    uint64_t limit=radio_now()+ACQUIRE_US*US;
    while (!stopping() && radio_now()<limit) {
        const uint32_t *words;
        uint64_t t0;
        rc=radio_capture(GUEST_SCAN,0,&words,&t0,NULL,NULL);
        if (rc==-ETIMEDOUT) continue;
        if (rc) return rc;
        silence++;
        unsigned base;
        int edge;
        if (!guest_sync(&pkt,words,ac,lap,uap,&base,&edge)) {
            struct bt_rx_detect d;
            bt_rx_scan_fast(words,GUEST_SCAN,lap,&d);
            if (d.found) syncs++;
            if (pkt.amp>peak) peak=pkt.amp;
            continue;
        }
        uint64_t epoch=t0+edge*RADIO_SAMPLE;
        air_link *l=links;
        l->address=GUEST_ADDR;
        unsigned due=0;
        bool partial=false,pending=false;
        for (unsigned f=1;f<join_frames && !stopping();f++) {
            unsigned c=(base+4*f)&GUEST_MASK;
            uint64_t at=epoch+(uint64_t)f*FRAME;
            if ((rc=radio_tune(mhz(c)))) return rc;
            rc=listen_at(at,c,GUEST_ADDR);
            if (rc==-ETIME || rc==-ETIMEDOUT) { late++; continue; }
            if (rc) return rc;
            if (!pkt.found || pkt.h.lt_addr!=GUEST_ADDR || pkt.h.type!=BT_TYPE_POLL) continue;
            epoch+=pkt.shift*RADIO_SAMPLE;
            at+=pkt.shift*RADIO_SAMPLE;
            if (!l->rx++) due=f;
            if (pending && pkt.h.arqn) {
                if (partial) { l->generated++; due+=GUEST_PERIOD; }
                partial=!partial;
                pending=false;
            }
            bool send=partial || f>=due;
            uint8_t raw[54];
            guest_report(raw,l->generated);
            struct bt_header h={.lt_addr=GUEST_ADDR,.flow=1,.arqn=1,.seqn=!partial,
                                .type=send?BT_TYPE_DH1:BT_TYPE_NULL};
            size_t n=bt_encode_packet(lap,uap,((c+2)>>1)&63,&h,NULL,partial?1:2,
                                      raw+(partial?27:0),send?27:0,bits);
            if ((rc=radio_stage(bits,n,mhz(c+2)))) return rc;
            uint64_t now=radio_now();
            unsigned lead=now>=at+SLOT?0:(at+SLOT-now)/US;
            if (lead<min_lead) min_lead=lead;
            rc=send_at(at+SLOT,mhz((c+4)&GUEST_MASK));
            if (rc==-ETIME) { late++; continue; }
            if (rc) return rc;
            if (pending) l->retries++;
            pending=send;
            l->tx++;
        }
        if (stopping()) return -ECANCELED;
        return l->generated ? 0 : -ENOTCONN;
    }
    return -ETIMEDOUT;
}
