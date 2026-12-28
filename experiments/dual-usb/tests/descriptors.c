// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "descriptors.h"
#define desc receiver_desc
#include "receiver_desc.h"
#undef desc

// Never enabled in firmware. It exists to price a four-player layout.
static const uint8_t conf_four[]={ CONFIG_HEADER(4), PAD_INTERFACE(0), PAD_INTERFACE(1), PAD_INTERFACE(2), PAD_INTERFACE(3) };

static void check(const uint8_t *c,size_t size,int pads) {
    assert(c[0]==9 && c[1]==TUSB_DESC_CONFIGURATION && (c[2]|c[3]<<8)==size && c[4]==pads);
    unsigned in=0, out=0, in_count=0;
    int itf=-1, left=0;
    for (size_t i=9;i<size;i+=c[i]) {
        assert(c[i] && i+c[i]<=size);
        if (c[i+1]==TUSB_DESC_INTERFACE) {
            assert(!left && c[i+2]==++itf && !c[i+3] && c[i+4]==2 && c[i+5]==TUSB_CLASS_HID && !c[i+6] && !c[i+7]);
            assert(c[i+8]==4+itf);
            left=2;
        } else if (c[i+1]==HID_DESC_TYPE_HID) assert((c[i+7]|c[i+8]<<8)==sizeof(desc));
        else {
            assert(c[i+1]==TUSB_DESC_ENDPOINT && c[i+3]==TUSB_XFER_INTERRUPT && (c[i+4]|c[i+5]<<8)==64 && c[i+6]==1);
            unsigned ep=c[i+2]&15, *used=c[i+2]&0x80 ? &in : &out;
            assert(ep && ep<EP_COUNT && !(*used&1u<<ep));
            *used|=1u<<ep;
            in_count+=used==&in;
            left--;
        }
    }
    assert(itf==pads-1 && !left);
    // TinyUSB dwc2 allocation in 32-bit words, with its worst-case DMA area.
    // FIFO: RX = 13+1+2*(64/4+1)+2*endpoints, then 16 for each IN endpoint.
    unsigned words=14+2*17+2*EP_COUNT+16*(1+in_count)+2*EP_COUNT;
    assert(1+in_count<=EP_IN_COUNT && words<=FIFO_WORDS);
    printf("PASS %d pad(s): %zu-byte configuration, IN endpoints %u/%d with EP0, FIFO %u/%d words\n",
           pads,size,1+in_count,EP_IN_COUNT,words,FIFO_WORDS);
}

int main(void) {
    assert(sizeof(desc)==sizeof(receiver_desc) && !memcmp(desc,receiver_desc,sizeof(desc)));
    // One top-level gamepad collection, input report 1 of 63 bytes.
    int depth=0, top=0, id=0, count=0, bits=0, input=0;
    for (size_t i=0;i<sizeof(desc);) {
        int n=(desc[i]&3)==3 ? 4 : desc[i]&3, tag=desc[i]&0xfc;
        assert(i+n<sizeof(desc));
        int v=n ? desc[i+1] : 0;
        if (tag==0xa0) top+=!depth++;
        if (tag==0xc0) depth--;
        if (tag==0x84) id=v;
        if (tag==0x94) count=v;
        if (tag==0x74) bits=v;
        if (tag==0x80) { assert(id==1); input+=count*bits; }
        i+=1+n;
    }
    assert(top==1 && !depth && input==63*8);
    puts("PASS report descriptor equals the receiver in this checkout, one collection, 63-byte input");
    check(conf_one,sizeof(conf_one),1);
    check(conf_two,sizeof(conf_two),2);
    check(conf_four,sizeof(conf_four),4);
    assert(1+4+1>EP_IN_COUNT);
    puts("PASS a fifth IN endpoint (for example CDC serial beside four pads) exceeds the limit");
}
