#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Check the HID descriptor and feature report routing in usb.c. The settings
# behind it are covered by delivery.sh. No USB devices are opened.
set -eu
dest=.local/usb.c
cat > "$dest" <<'C'
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ds4.h"
#include "feedback.h"
#include "settings.h"
#include "trace.h"
uint32_t trace[TRACE_COUNT];
typedef enum {HID_REPORT_TYPE_INVALID,HID_REPORT_TYPE_INPUT,HID_REPORT_TYPE_OUTPUT,HID_REPORT_TYPE_FEATURE} hid_report_type_t;
static int paged, written, managed;
static uint16_t timing_read(uint8_t id,uint8_t *b,uint16_t n){return 0;}
profile_t settings_current(void){return DEFAULT_PROFILE;}
void settings_read(uint8_t *b){memset(b,0,32);b[0]=1;b[29]=1;}
void settings_delivery(const uint8_t *b,size_t n){}
void settings_set(const uint8_t *b,size_t n){}
void settings_page(uint8_t id,uint8_t *b){paged=id;memset(b,id,60);}
void settings_write(uint8_t id,const uint8_t *b,size_t n){assert(n==60);written=id;}
void settings_manage(const uint8_t *b,size_t n){assert(n==60 && b[1]==5);managed++;}
C
sed -n '/^static const uint8_t desc\[\]/,/^};/p; /^static ds4_t last;/,/^void usb_start/p' main/usb.c | sed '$d' >> "$dest"
cat >> "$dest" <<'C'
int main(void) {
    // Walk the short items. Collect the size of every feature report.
    int size[256]={0}, usage[256]={0}, id=0, count=0, bits=0, use=0;
    for (size_t i=0;i<sizeof(desc);) {
        uint8_t tag=desc[i]&0xfc, n=(desc[i]&3)==3 ? 4 : desc[i]&3;
        assert(i+n<sizeof(desc));
        int v=n ? desc[i+1] : 0;
        if (tag==0x84) id=v;
        if (tag==0x94) count=v;
        if (tag==0x74) bits=v;
        if (tag==0x08) use=v;
        if (tag==0xb0) { assert(!size[id]); size[id]=count*bits/8; usage[id]=use; }
        i+=1+n;
    }
    assert(size[0xda]==60 && size[0xdb]==60 && size[0xdc]==60 && size[0xd9]==32);
    for (int i=0xd0;i<0xdc;i++) assert(usage[i]!=usage[0xdc]);
    uint8_t b[60]={0};
    for (int i=0xda;i<=0xdc;i++) {
        paged=0;
        assert(tud_hid_get_report_cb(0,i,HID_REPORT_TYPE_FEATURE,b,60)==60 && paged==i && b[59]==i);
        paged=0;
        assert(!tud_hid_get_report_cb(0,i,HID_REPORT_TYPE_FEATURE,b,59) && !paged);
    }
    assert(tud_hid_get_report_cb(0,0xd9,HID_REPORT_TYPE_FEATURE,b,60)==32);
    assert(b[0]==1 && b[1]==1 && b[2]==15 && !b[3]);
    b[1]=5;
    tud_hid_set_report_cb(0,0xdc,HID_REPORT_TYPE_FEATURE,b,60);
    assert(managed==1 && !written);
    tud_hid_set_report_cb(0,0xdc,HID_REPORT_TYPE_OUTPUT,b,60);
    assert(managed==1);
    tud_hid_set_report_cb(0,0xda,HID_REPORT_TYPE_FEATURE,b,60);
    assert(managed==1 && written==0xda);
    puts("PASS HID descriptor sizes, capability mask and DA/DB/DC routing");
}
C
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink "$dest" -o .local/usb
.local/usb
