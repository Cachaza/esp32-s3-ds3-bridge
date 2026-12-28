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

// On success leave the first validated response in packet for the normal
// receive path, including any DM1/DH1 data. Never deliver it twice.
static int role_handoff(struct spp_link *l, const struct bt_fhs *old,
                        struct bt_fhs *self, uint32_t clock, uint64_t at,
                        struct link_start *next) {
    static uint8_t bits[400], id[68];
    bool polling=false;
    bt_id_packet(old->lap,id);
    self->lt_addr=1;
    // At most newconnectionTO per phase, including missed deadlines.
    for (unsigned left=ROLE_TIMEOUT_FRAMES; left; --left,at+=FRAME,clock+=4) {
        if (l->stop || l->disconnect) return 0;
        clock&=ROLE_CLOCK_MASK;
        self->clk27_2=clock>>2;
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
                next->skew=packet.shift*RADIO_SAMPLE; // center on the ID, as in page_out
                left=ROLE_TIMEOUT_FRAMES+1; // start a new timer after the increment
            }
            continue;
        }
        COUNT(ROLE_POLLS);
        uint64_t t0;
        const uint32_t *words;
        rc=radio_capture(PACKET_SAMPLES,at+SLOT+next->skew-8*US,&words,&t0,NULL,NULL);
        if (rc==-ETIMEDOUT) continue;
        if (rc) return rc;
        packet_begin(&packet,id,self->lt_addr,self->uap,((clock+2)>>1)&63);
        memset(packet.raw,0,sizeof packet.raw);
        packet_feed(&packet,words,0,PACKET_SAMPLES);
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
