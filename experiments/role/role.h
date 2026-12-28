// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_bb.h"
#include "bt_br/bt_host.h"
#include "spp_lmp.h"
#include "trace.h"

// Core Vol 2 C §§3, 4.1.1, 4.4.2, 5. PDU integers and BD_ADDR are LSB first.
// Keep all decisions in the radio task. Only telemetry crosses to the console.
enum {
    ROLE_AUTO=35, ROLE_DH1_RATE=1|(1<<1), // no FEC, one slot
    ROLE_FEATURES_REQ=39, ROLE_FEATURES_RES=40, ROLE_SLOT_OFFSET=52, ROLE_SWITCH_REQ=19,
    ROLE_BITS=(1<<3)|(1<<5), // slot offset and role switch
    ROLE_CLOCK_MASK=0x0fffffff, ROLE_SLOT_MASK=ROLE_CLOCK_MASK>>1,
    ROLE_TIMEOUT_FRAMES=32/2, // Core Vol 2 B, newconnectionTO, two slots/frame
    // First-link lab estimate: budget 64 slots between polls. Allow two
    // intervals (minimum 32 slots). Never negotiate a non-default QoS.
    ROLE_LEAD_SLOTS=2*64,
    // Quarter of a 1250 us frame, rounded down to whole microseconds.
    // Avoid sampling the new clock right at its frame rollover.
    ROLE_OFFSET_US=1250/4,
};
// A physical DS3 spaced fragments by 9 frames (11.25 ms). Compare
// full rate with two-player turns and two divisors of that observed period.
// Three-second blocks give ~130 reports at 44 Hz and up to two full cycles after a quick connection.
static inline unsigned role_stride(unsigned frame) {
    static const uint8_t frames[]={3,1,2,9};
    return frames[(frame/(3000000/1250))%sizeof frames];
}

enum role_phase { ROLE_NEW, ROLE_QUERY, ROLE_REQUEST, ROLE_ACCEPTED, ROLE_FALLBACK, ROLE_CENTRAL, ROLE_ABORT };
struct role_trial {
    enum role_phase phase;
    bool known,stay_peripheral;
    uint8_t features;
    uint32_t due; // old central's 28-bit clock in half slots
};

// Only the bound DS3 can page this lab. After an unsuccessful handoff
// accept its next connection on the original clock. Do not disconnect a
// working link or inherit this decision across a reboot.
static inline bool role_retry_as_peripheral(unsigned phase,unsigned inputs,unsigned timeout) {
    return phase==ROLE_ABORT || phase==ROLE_ACCEPTED || (phase==ROLE_CENTRAL && !inputs) ||
           (phase==ROLE_FALLBACK && timeout);
}

static inline bool role_due(uint32_t now, uint32_t due) {
    return ((now-due)&ROLE_CLOCK_MASK) < (1u<<27);
}

static inline void role_complete(struct role_trial *r, struct bt_host *h, bool promoted) {
    const uint8_t accept[]={LMP_ACCEPTED<<1,LMP_HOST_CONNECTION};
    const uint8_t done=LMP_SETUP_COMPLETE<<1;
    // A queued switch request still awaiting a baseband ACK cannot safely
    // be replaced with a different payload under the same SEQN. Abandon
    // this lab connection instead of sending a stale switch instant.
    for (unsigned i=0;i<h->count;i++) {
        const struct bt_acl *a=&h->queue[(h->head+i)%BT_HOST_QUEUE];
        if (a->llid==3 && (a->data[0]==(ROLE_SWITCH_REQ<<1|1) ||
                           a->data[0]==(ROLE_SLOT_OFFSET<<1|1))) {
            r->phase=ROLE_ABORT;
            SET(ROLE_STATE,r->phase);
            return;
        }
    }
    if (h->count>BT_HOST_QUEUE-(promoted ? 2 : 1)) {
        COUNT(ROLE_FULL);
        r->phase=ROLE_ABORT;
        SET(ROLE_STATE,r->phase);
        return;
    }
    r->phase=promoted ? ROLE_CENTRAL : ROLE_FALLBACK;
    SET(ROLE_STATE,r->phase);
    if (!bt_host_queue(h,3,accept,sizeof accept) ||
        (promoted && !bt_host_queue(h,3,&done,1))) COUNT(ROLE_FULL);
}

static inline void role_request(struct role_trial *r, struct bt_host *h,
                                const struct bt_fhs *self, uint32_t clock) {
    if ((r->features & ROLE_BITS)!=ROLE_BITS || h->count>BT_HOST_QUEUE-2) {
        if (h->count>BT_HOST_QUEUE-2) COUNT(ROLE_FULL);
        role_complete(r,h,false);
        return;
    }
    const uint8_t offset[]={ROLE_SLOT_OFFSET<<1|1,ROLE_OFFSET_US&255,ROLE_OFFSET_US>>8,self->lap,self->lap>>8,
                            self->lap>>16,self->uap,self->nap,self->nap>>8};
    uint32_t slot=((clock>>1)+ROLE_LEAD_SLOTS)&ROLE_SLOT_MASK;
    const uint8_t req[]={ROLE_SWITCH_REQ<<1|1,slot,slot>>8,slot>>16,slot>>24};
    bt_host_queue(h,3,offset,sizeof offset);
    bt_host_queue(h,3,req,sizeof req);
    r->due=slot<<1;
    r->phase=ROLE_REQUEST;
    SET(ROLE_INSTANT,slot);
    SET(ROLE_STATE,r->phase);
}

// Return true when the ordinary LMP responder must not reply as well.
static inline bool role_lmp(struct role_trial *r, struct bt_host *h,
                             const struct bt_fhs *self, uint32_t clock,
                             const uint8_t *p, size_t n) {
    if (!n) return false;
    bool request=p[0]==(ROLE_FEATURES_REQ<<1);
    if (request || p[0]==(ROLE_FEATURES_RES<<1|1)) {
        if (n!=9) return true;
        r->known=true;
        r->features=p[1];
        SET(ROLE_FEATURES,0x100u|p[1]); // distinguish unknown from all zero
        if (!request && r->phase==ROLE_QUERY) role_request(r,h,self,clock);
        return !request;
    }
    if (p[0]==(LMP_HOST_CONNECTION<<1)) {
        if (n!=1 || r->phase!=ROLE_NEW) return true;
        if (r->stay_peripheral) role_complete(r,h,false);
        else if (r->known) role_request(r,h,self,clock);
        else {
            uint8_t req[9]={ROLE_FEATURES_REQ<<1|1,ROLE_BITS|(SPP_MAX_SLOTS>1?3:0),4};
            if (!bt_host_queue(h,3,req,sizeof req)) {
                COUNT(ROLE_FULL);
                role_complete(r,h,false);
            } else {
                r->phase=ROLE_QUERY;
                r->due=(clock+2*ROLE_LEAD_SLOTS)&ROLE_CLOCK_MASK;
                SET(ROLE_STATE,r->phase);
            }
        }
        return true;
    }
    if (p[0]==(LMP_ACCEPTED<<1|1) && n==2 && p[1]==ROLE_SWITCH_REQ &&
        r->phase==ROLE_REQUEST) {
        r->phase=ROLE_ACCEPTED;
        SET(ROLE_STATE,r->phase);
        return true;
    }
    if (p[0]==(4<<1|1) && n==3 &&
        ((r->phase==ROLE_QUERY && p[1]==ROLE_FEATURES_REQ) ||
         ((r->phase==ROLE_REQUEST || r->phase==ROLE_ACCEPTED) &&
          (p[1]==ROLE_SWITCH_REQ || p[1]==ROLE_SLOT_OFFSET)))) {
        SET(ROLE_REJECT,p[2]);
        role_complete(r,h,false);
        return true;
    }
    return false;
}

static inline size_t role_packet(const struct bt_fhs *net, uint32_t c,
                                  const struct bt_fhs *next, uint8_t *bits) {
    struct bt_header header={.lt_addr=net->lt_addr,.flow=1,
                             .type=next ? BT_TYPE_FHS : BT_TYPE_POLL};
    return bt_encode_packet(net->lap,net->uap,(c>>1)&63,&header,next,0,NULL,0,bits);
}
