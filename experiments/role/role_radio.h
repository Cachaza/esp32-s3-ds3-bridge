// SPDX-License-Identifier: AGPL-3.0-or-later
// Included by spp_role.c in the serial lab only. Uses the same packet scratch
// space and the same radio task as a normal connection. No second radio.
#pragma once
struct ahead;
static int page_listen(uint64_t at, const uint8_t *id, struct ahead *next);

static unsigned role_mhz(const struct bt_fhs *net, uint32_t c) {
    uint32_t addr=((net->uap&15u)<<24)|net->lap;
    return 2402+bt_hop_connection(addr,c&ROLE_CLOCK_MASK);
}

// The ID is still on the old clock. Acquire the first new-clock header
// independently, in one pass, while the rest of the slot is arriving.
struct role_window { uint32_t lap; int start,extra; struct work *resume; };
static void role_reply(void *arg) { reply_work(((struct role_window *)arg)->resume); }
static size_t role_feed(void *arg, const uint32_t *words, size_t from, size_t count) {
    struct role_window *w=arg;
    if (!from) {
        struct bt_rx_detect d;
        // Match the link loop's idle reacquisition scan and error budget.
        // 2,048 samples cover the preamble and sync with margin on both sides.
        bt_rx_scan_fast(words,128*SPS,w->lap,&d);
        int radius=LEAD_SAMPLES+w->extra;
        w->start=radius;
        if (d.found && d.errors<=5) {
            if (!w->resume) COUNT(ROLE_POLL_SYNC);
            // The sync follows the four-symbol preamble. packet_head
            // centers its search half a symbol before LEAD_SAMPLES.
            int shift=d.sample-4*SPS-LEAD_SAMPLES-radius+SPS/2;
            if (!w->resume) SET(ROLE_POLL_SHIFT,shift);
            if (shift>=-radius && shift<=radius && !(shift&3))
                w->start+=shift;
        }
        size_t need=packet_feed(&packet,words+w->start,0,count-w->start);
        packet.shift+=w->start-radius;
        if (w->resume && packet.found) {
            SET(ROLE_RELOCK_SHIFT,packet.shift);
            COUNT(ROLE_RELOCKS);
            unsigned slots=packet_slots(packet.h.type);
            if (slots>1) render_reply(w->resume,slots);
        }
        return need ? need+w->start : 0;
    }
    size_t need=packet_feed(&packet,words,from-w->start,count);
    return need ? need+w->start : 0;
}

// On success leave the first validated response in packet for the normal
// receive path, including any DM1/DH1 data. Never deliver it twice.
static int role_handoff(struct spp_link *l, const struct bt_fhs *old,
                        struct bt_fhs *self, uint32_t clock, uint64_t at,
                        struct link_start *next) {
    static uint8_t bits[400], id[68];
    bool polling=false;
    SET(ROLE_ID_SHIFT,0);
    SET(ROLE_POLL_RX,0);
    SET(ROLE_POLL_PEAK,0);
    SET(ROLE_POLL_SYNC,0);
    SET(ROLE_POLL_SHIFT,0);
    bt_id_packet(old->lap,id);
    self->lt_addr=1;
    // At most newconnectionTO per phase, including missed deadlines.
    for (unsigned left=ROLE_TIMEOUT_FRAMES; left; --left,at+=FRAME,clock+=4) {
        if (l->stop || l->disconnect) return 0;
        clock&=ROLE_CLOCK_MASK;
        // FHS starts before the delayed frame edge. The new clock is
        // still in its preceding frame (Core Vol 2 B 8.6.5).
        if (!polling) self->clk27_2=((clock-4)&ROLE_CLOCK_MASK)>>2;
        const struct bt_fhs *net=polling ? self : old;
        size_t n=role_packet(net,clock,polling ? NULL : self,bits);
        int rc=radio_stage(bits,n,role_mhz(net,clock));
        if (rc) return rc;
        if (radio_now()+RADIO_LEAD_US*US>at) { COUNT(ROLE_LATE); continue; }
        radio_gain(next->gain);
        rc=radio_send(at,role_mhz(net,clock+2));
        if (rc==-ETIME) { COUNT(ROLE_LATE); continue; }
        if (rc) return rc;
        if (!polling) {
            COUNT(ROLE_FHS);
            rc=page_listen(at+SLOT,id,NULL);
            if (rc<0) return rc;
            if (rc) {
                COUNT(ROLE_ID);
                bt_id_packet(self->lap,id);
                polling=true;
                // The first new edge is inside the FHS slot. Use the
                // following edge, after ID, with the advertised clock + 2.
                at+=ROLE_OFFSET_US*US;
                SET(ROLE_ID_SHIFT,packet.shift);
                next->skew=packet.shift*RADIO_SAMPLE; // center on the ID, as in page_out
                left=ROLE_TIMEOUT_FRAMES+1; // start a new timer after the increment
            }
            continue;
        }
        COUNT(ROLE_POLLS);
        uint64_t t0;
        struct role_window window={.lap=self->lap};
        packet_begin(&packet,id,self->lt_addr,self->uap,((clock+2)>>1)&63);
        memset(packet.raw,0,sizeof packet.raw);
        rc=radio_stream(false,HEAD_SAMPLES+2*LEAD_SAMPLES,
                        at+SLOT+next->skew-2*LEAD_SAMPLES*RADIO_SAMPLE,
                        &t0,NULL,role_feed,&window);
        if (rc==-ETIMEDOUT) continue;
        if (rc) return rc;
        COUNT(ROLE_POLL_RX);
        if (packet.amp>GET(ROLE_POLL_PEAK)) SET(ROLE_POLL_PEAK,packet.amp);
        if (packet.found) SET(ROLE_POLL_SHIFT,packet.shift);
        if (!packet.found) continue;
        uint8_t type=packet.h.type;
        if (type!=BT_TYPE_NULL && type!=BT_TYPE_DM1 && type!=BT_TYPE_DH1) continue;
        COUNT(ROLE_ACK);
        next->master=true;
        next->fhs=self;
        next->first=clock+2;
        next->epoch=at+SLOT;
        return 1;
    }
    SET(ROLE_TIMEOUT,polling ? 3 : 2);
    // The last failed capture ends before the timeout. The old loop skips
    // expired slots, keeping its clock, queues, and sequence numbers.
    return 0;
}
