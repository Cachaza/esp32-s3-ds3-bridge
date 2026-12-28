// SPDX-License-Identifier: AGPL-3.0-or-later
// Included by the serial bench and the modulated-packet test.
static void begin_packet(unsigned address,unsigned clock) {
    // packet_bits accumulates with OR. Each capture owns clean storage.
    memset(pkt.raw,0,sizeof pkt.raw);
    packet_begin(&pkt,ac,address,uap,(clock>>1)&63);
}
struct window { int start; };
static size_t feed(void *arg,const uint32_t *words,size_t from,size_t n) {
    struct window *w=arg;
    if (from) {
        size_t need=packet_feed(&pkt,words,from-w->start,n);
        return need ? need+w->start : 0;
    }
    // Same independent edge acquisition as the successful DS3 handoff.
    struct bt_rx_detect d;
    bt_rx_scan_fast(words,128*SPS,lap,&d);
    int delta=d.sample-4*SPS-2*LEAD_SAMPLES+SPS/2;
    w->start=LEAD_SAMPLES;
    if (d.found && d.errors<=5 && delta>=-LEAD_SAMPLES && delta<=LEAD_SAMPLES && !(delta&3))
        w->start+=delta;
    size_t need=packet_feed(&pkt,words+w->start,0,n-w->start);
    if (emulating && pkt.synced && !pkt.found && pkt.h.lt_addr && pkt.h.lt_addr<=count) {
        // Do not assume a turn order. Decode the actual link, with the
        // normal HEC, FEC and address checks before accepting any bytes.
        packet_begin(&pkt,ac,pkt.h.lt_addr,uap,pkt.clk6);
        need=packet_feed(&pkt,words+w->start,0,n-w->start);
    }
    pkt.shift+=w->start-LEAD_SAMPLES;
    if (pkt.synced) syncs++;
    if (pkt.amp>peak) peak=pkt.amp;
    if (pkt.found && pkt.h.type!=BT_TYPE_DH1 &&
        pkt.h.type!=(emulating ? BT_TYPE_POLL : BT_TYPE_NULL)) pkt.found=false;
    return pkt.found && need ? need+w->start : 0;
}
