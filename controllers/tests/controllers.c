// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "target.h"
#include "xbox.h"
#include "bt_br/bt_host.h"
#include "trace.h"
#include "profile.h"
#include "ds4.h"

uint32_t trace[TRACE_COUNT];
static pad_t last;
static int reports;
static size_t room(void *ctx) { (void)ctx; return sizeof(last); }
static void accept(void *ctx,const uint8_t *p,size_t n) {
    (void)ctx;
    assert(n==sizeof(last));
    memcpy(&last,p,n);
    reports++;
}
static ds4_t usb(pad_t p) {
    profile_t profile=DEFAULT_PROFILE;
    return ds4_encode(transform(p,&profile,0),0);
}
static void feed(struct bt_host *h,unsigned cid,const uint8_t *data,size_t n) {
    uint8_t packet[128]={n,0,cid,0};
    assert(n<=sizeof(packet)-4);
    memcpy(packet+4,data,n);
    for (size_t i=0;i<n+4;i+=BT_HOST_MTU) {
        size_t len=n+4-i;
        if (len>BT_HOST_MTU) len=BT_HOST_MTU;
        assert(bt_host_receive(h,i?1:2,packet+i,len));
    }
}
static const uint8_t *take(struct bt_host *h,unsigned cid) {
    assert(h->count);
    struct bt_acl *a=&h->queue[h->head];
    assert(a->llid==2 && a->data[2]==cid && a->data[3]==0);
    bt_host_ack(h);
    return a->data+4;
}
static void setup_channel(struct bt_host *h,unsigned i) {
    uint8_t local=64+i, remote=0x90+i;
    const uint8_t *cmd=take(h,1);
    assert(cmd[0]==2 && cmd[4]==0x11+2*i && cmd[6]==local);
    uint8_t res[]={3,cmd[1],8,0,remote,0,local,0,1,0,0,0};
    feed(h,1,res,sizeof(res)); // pending
    assert(!h->count && !h->open);
    res[8]=0;
    res[1]++;
    feed(h,1,res,sizeof(res)); // unrelated reply
    assert(!h->count && !h->open);
    res[1]--;
    feed(h,1,res,sizeof(res));
    cmd=take(h,1);
    assert(cmd[0]==4 && cmd[4]==remote);
    uint8_t cfg[]={4,52,4,0,local,0,0,0};
    uint8_t ok[]={5,cmd[1],6,0,local,0,0,0,0,0};
    if (i) feed(h,1,ok,sizeof(ok));
    feed(h,1,cfg,sizeof(cfg));
    cmd=take(h,1);
    assert(cmd[0]==5 && cmd[1]==52 && cmd[4]==remote);
    if (!i) feed(h,1,ok,sizeof(ok));
    assert(h->open==(i==1));
}
static void sony(struct bt_host *h,unsigned model) {
    int before=reports;
    uint8_t short_report[]={0xa1,1,11,22,33,44,0x24,0x21,1,9,255};
    feed(h,65,short_report,sizeof(short_report)-1);
    short_report[6]=0x2f;
    feed(h,65,short_report,sizeof(short_report));
    assert(reports==before);
    short_report[6]=0x24;
    feed(h,65,short_report,sizeof(short_report));
    ds4_t d=usb(last);
    assert(reports==before+1 && d.face_hat==0x24 && d.buttons==0x21 && d.ps_counter==1);
    assert(d.x==11 && d.y==22 && d.rx==33 && d.ry==44 && d.l2==9 && d.r2==255);
    // Independent zlib.crc32 vectors including the HIDP input prefix.
    uint8_t ps4[79]={0xa1,0x11,0,0,0,255,1,128,0x28,255,1,1,254,[75]=0xf0,0x8c,0x91,0x2c};
    uint8_t ps5[79]={0xa1,0x31,0,0,255,1,128,1,254,0,0x28,255,1,[75]=0xe9,0x6d,0xef,0x15};
    uint8_t *packet=model==MODEL_DS4?ps4:ps5;
    feed(h,65,model==MODEL_DS4?ps5:ps4,79);
    feed(h,65,packet,79);
    d=usb(last);
    assert(reports==before+2 && d.face_hat==0x28 && d.buttons==255 && d.ps_counter==1);
    assert(!d.x && d.y==255 && d.rx==1 && d.ry==128 && d.l2==1 && d.r2==254);
    packet[8]^=1;
    feed(h,65,packet,79);
    assert(reports==before+2);
}
static void nintendo(struct bt_host *h) {
    int before=reports;
    const uint8_t *cmd=take(h,0x91);
    assert(cmd[0]==0xa2 && cmd[1]==1 && cmd[11]==3 && cmd[12]==0x30);
    uint8_t basic[]={0xa1,0x3f,0xc3,0x12,8,0,128,0,1,0,2,0,255};
    feed(h,65,basic,sizeof(basic)-1);
    feed(h,65,basic,sizeof(basic));
    ds4_t d=usb(last);
    assert(reports==before+1 && d.face_hat==0x68 && d.ps_counter==1 && d.buttons==0x2c);
    assert(d.x==128 && d.y==1 && d.rx==2 && d.ry==255 && d.l2==255 && d.r2==255);
    uint8_t full[50]={0xa1,0x30,0,0,0x44,0x19,0x86,0,8,255,0xff,15,0};
    feed(h,65,full,sizeof(full));
    d=usb(last);
    assert(reports==before+2 && d.face_hat==0x21 && d.buttons==0x56 && d.ps_counter==1);
    assert(d.x==128 && d.y==0 && d.rx==255 && d.ry==255 && d.l2==255 && d.r2==0);
}
static void classic(unsigned model) {
    struct bt_host h={.rx_space=room,.rx_data=accept};
    int before=reports;
    assert(!bt_host_connect(&h,0));
    assert(bt_host_connect(&h,model));
    assert(!bt_host_connect(&h,model));
    uint8_t first[]={0xa1,1,11,22,33,44,0x24,0x21,1,9,255};
    feed(&h,65,first,sizeof(first));
    assert(reports==before);
    setup_channel(&h,0);
    setup_channel(&h,1);
    if (model==MODEL_PRO) nintendo(&h); else sony(&h,model);
    uint8_t close[]={6,55,4,0,65,0,0x91,0};
    feed(&h,1,close,sizeof(close));
    assert(!h.open && take(&h,1)[0]==7);
    assert(!bt_host_receive(&h,1,first,1)); // orphan continuation
    uint8_t bad[]={0xff,0xff,65,0};
    assert(!bt_host_receive(&h,2,bad,sizeof(bad)));
}
static void xbox(void) {
    assert(xbox_model(0x045e,0x0b20) && xbox_model(0x045e,0x0b13));
    assert(!xbox_model(0x054c,0x0b13) && !xbox_model(0x045e,0x02fd));
    uint8_t raw[16]={0,128,0,0,255,255,0,64,255,3,0,2,8,0xdb,0x7c,1};
    pad_t p;
    for (int i=0;i<15;i++) assert(!xbox_input(&p,1,raw,i));
    assert(!xbox_input(&p,2,raw,16));
    for (int i=15;i<=16;i++) {
        assert(xbox_input(&p,1,raw,i));
        ds4_t d=usb(p);
        assert(d.x==128 && !d.y && d.rx==255 && d.ry==64 && d.l2==255 && d.r2==128);
        assert(d.face_hat==0xf7 && d.buttons==255 && d.ps_counter==1);
    }
    raw[12]=9; assert(!xbox_input(&p,1,raw,16));
    raw[12]=0; raw[9]=4; assert(!xbox_input(&p,1,raw,16));
    memset(raw,0,sizeof(raw));
    assert(xbox_input(&p,1,raw,16) && p.hat==8 && !p.buttons);
}
int main(void) {
    uint8_t addr[6];
    assert(parse_target("ds5 01:23:45:67:89:Ab",21,addr)==MODEL_DS5 && addr[0]==1 && addr[5]==0xab);
    assert(!parse_target("ds5 ff:ff:ff:ff:ff:ff",21,addr));
    assert(!parse_target("pro 00:00:00:00:00:00",21,addr));
    assert(!parse_target("ds4 01:23:45:67:89:zz",21,addr));
    assert(!parse_target("ds4 01:23:45:67:89:ab!",22,addr));
    xbox(); classic(MODEL_DS4); classic(MODEL_DS5); classic(MODEL_PRO);
    puts("PASS Xbox BLE, DS4, DualSense, Switch Pro synthetic input through profile and USB encoder");
    puts("PASS target selection, outgoing HID setup, pending and unrelated replies, fragmentation, CRC, disconnect");
}
