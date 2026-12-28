// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <string.h>
#include <math.h>
#include <stdio.h>
#include "links.h"
#include "spp_packet.h"
#include "bt_br/bt_gfsk.h"
#include "bt_br/bt_rx.h"
static struct packet pkt;
static uint8_t ac[68];
static unsigned count=4,lap=0x345678,uap=0x56,syncs,peak;
static bool emulating=true;
#include "window.h"

int main(void) {
    bt_dh_init();
    bt_id_packet(lap,ac);
    for (unsigned f=0;f<50;f++) {
        struct bt_header h={.lt_addr=1+f%count,.type=BT_TYPE_DH1,.flow=1};
        uint8_t payload[27],bits[400];
        memset(payload,255-f,sizeof payload);
        size_t n=bt_encode_packet(lap,uap,(2*f)&63,&h,NULL,2,payload,sizeof payload,bits);
        float i[6400],q[6400];
        static uint32_t samples[6400] __attribute__((aligned(16)));
        bt_gfsk_modulate(bits,n,SPS,.32f,.5f,0,1.f,i,q);
        for (size_t j=0;j<n*SPS;j++)
            samples[2*LEAD_SAMPLES-8+j]=((lrintf(i[j]*150)&1023)<<10)|(lrintf(q[j]*150)&1023);
        begin_packet(1,4*f);
        struct window w;
        unsigned head=HEAD_SAMPLES+2*LEAD_SAMPLES;
        if (feed(&w,samples,0,head)>head) feed(&w,samples+head,head,6400-head);
        uint8_t llid,*data;
        size_t size;
        assert(pkt.found && pkt.h.lt_addr==h.lt_addr);
        assert(packet_payload(&pkt,&llid,&data,&size));
        assert(llid==2 && size==sizeof payload && !memcmp(data,payload,size));
    }
    puts("PASS consecutive DH1s across all four addresses");
}
