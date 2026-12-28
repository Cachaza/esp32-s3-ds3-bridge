// SPDX-License-Identifier: AGPL-3.0-or-later
// Central-side HIDP over yu1745's Basic Rate link. No SDP, bonding or
// authentication. A peer that needs those services cannot use this host.
#include "acl.h"
#include "classic_input.h"
#include "trace.h"

enum { CONTROL_CID=64, INTERRUPT_CID=65 };

static void request_channel(struct bt_host *h,unsigned i) {
    uint8_t payload[4];
    put(payload,0x11+2*i);
    put(payload+2,CONTROL_CID+i);
    h->pending_id=++h->ident;
    signal_reply(h,2,h->pending_id,payload,sizeof(payload));
}

bool bt_host_connect(struct bt_host *h,uint8_t model) {
    if (model<MODEL_DS4 || model>MODEL_PRO || h->initiator) return false;
    h->initiator=true;
    h->model=model;
    request_channel(h,0);
    return true;
}

static void configured(struct bt_host *h,unsigned i,unsigned direction) {
    uint8_t before=h->configured;
    h->configured|=direction<<(2*i);
    if (before==h->configured) return;
    if (h->configured==3) request_channel(h,1);
    if (h->configured==15) {
        h->open=true;
        if (h->model==MODEL_PRO) {
            // Nintendo subcommand 03, standard full mode. Zero-amplitude
            // rumble encoding for both motors. Also accept default 3f.
            const uint8_t mode[]={0xa2,1,0,0,1,0x40,0x40,0,1,0x40,0x40,3,0x30};
            send_sdu(h,h->peer[1],mode,sizeof(mode));
        }
    }
}

static void signaling(struct bt_host *h,unsigned op,unsigned id,const uint8_t *p,size_t n) {
    uint8_t v[8]={0};
    unsigned cid=n>=2?le(p):0;
    unsigned i=cid-CONTROL_CID;
    switch (op) {
    case 3: // connection response, wait through a pending result
        if (n!=8 || !h->pending_id || id!=h->pending_id || le(p+4) || le(p+6)) return;
        i=le(p+2)-CONTROL_CID;
        if (i!=(unsigned)(h->configured==3) || cid<64 || h->peer[i] || h->peer[!i]==cid) return;
        h->pending_id=0;
        h->peer[i]=cid;
        COUNT(i?INTERRUPT:CONTROL);
        put(v,cid);
        h->config_id[i]=++h->ident;
        signal_reply(h,4,h->ident,v,4);
        break;
    case 4: // configuration request for local channel, basic mode
        if (n<4 || i>1 || !h->peer[i] || le(p+2)) return;
        put(v,h->peer[i]);
        signal_reply(h,5,id,v,6);
        configured(h,i,1);
        break;
    case 5:
        if (n<6 || i>1 || !h->peer[i] || id!=h->config_id[i] || le(p+2) || le(p+4)) return;
        configured(h,i,2);
        break;
    case 6:
        if (n!=4 || i>1 || !h->peer[i] || le(p+2)!=h->peer[i]) return;
        signal_reply(h,7,id,p,4);
        h->peer[i]=0; h->open=false; h->configured=0;
        break;
    case 8: signal_reply(h,9,id,p,n); break;
    case 10:
        if (n!=2) return;
        put(v,cid);
        if (cid!=2) put(v+2,1);
        signal_reply(h,11,id,v,cid==2?8:4);
        break;
    case 1: case 7: case 11: break;
    default: signal_reply(h,1,id,v,2);
    }
}

bool bt_host_rx_ready(const struct bt_host *h) {
    return h->rx_space && h->rx_space(h->ctx)>=sizeof(pad_t);
}

static void receive(struct bt_host *h,unsigned cid,const uint8_t *p,size_t n) {
    if (cid==1) {
        while (n>=4) {
            unsigned len=le(p+2);
            if (!p[1] || len>n-4) return;
            signaling(h,p[0],p[1],p+4,len);
            p+=len+4; n-=len+4;
        }
    } else if (cid==INTERRUPT_CID && h->open && n>=2 && p[0]==0xa1) {
        pad_t pad;
        if (!classic_input(&pad,h->model,p+1,n-1)) {
            SET(INVALID,(n-1)<<8|p[1]);
            return;
        }
        if (h->rx_data && bt_host_rx_ready(h)) {
            h->rx_data(h->ctx,(const uint8_t *)&pad,sizeof(pad));
            COUNT(INPUTS);
        }
    }
}

// Basic-mode L2CAP reassembly. Never consume a truncated controller packet.
bool bt_host_receive(struct bt_host *h,uint8_t llid,const uint8_t *p,size_t n) {
    if (llid==2) h->used=0;
    else if (llid!=1 || !h->used) return false;
    if (!n || n>sizeof(h->rx)-h->used) { h->used=0; return false; }
    memcpy(h->rx+h->used,p,n);
    h->used+=n;
    if (h->used<4) return true;
    size_t total=4+le(h->rx);
    if (total>sizeof(h->rx) || h->used>total) { h->used=0; return false; }
    if (total==h->used) {
        receive(h,le(h->rx+2),h->rx+4,total-4);
        h->used=0;
    }
    return true;
}

size_t bt_host_send_room(const struct bt_host *h) { return 0; }
bool bt_host_send(struct bt_host *h,const uint8_t *p,size_t n) { return false; }
void bt_host_grant(struct bt_host *h) {}
