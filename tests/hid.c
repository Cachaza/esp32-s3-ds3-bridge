#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bt_br/bt_host.h"
#include "ds4.h"
#include "input_cache.h"
#include "feedback.h"
#include "trace.h"
#include "controls.h"
#include "delivery.h"
#include "binding.h"
#include "timing.h"
radio_time_t pending_radio;
uint32_t trace[TRACE_COUNT];
static pad_t pad;
static size_t space(void *ctx){return 49;}
static void accept(void *ctx,const uint8_t *p,size_t n){assert(map_ds3(&pad,p,n));}
static void feed(struct bt_host *h,unsigned cid,const uint8_t *p,size_t n) {
    uint8_t b[54]={n,0,cid,0};
    memcpy(b+4,p,n);
    size_t first=n+4>27?27:n+4;
    assert(bt_host_receive(h,2,b,first));
    if(first<n+4) assert(bt_host_receive(h,1,b+first,n+4-first));
}
static void configure(struct bt_host *h,unsigned i) {
    uint8_t req[]={2,31,4,0,0x11+2*i,0,0x80+i,0};
    feed(h,1,req,sizeof(req));
    assert(h->count==2);
    assert(h->queue[h->head].data[8]==64+i);
    bt_host_ack(h);
    uint8_t id=h->queue[h->head].data[5];
    bt_host_ack(h);
    uint8_t config[]={4,32,4,0,64+i,0,0,0};
    feed(h,1,config,sizeof(config));
    assert(h->count==1 && h->queue[h->head].data[8]==0x80+i);
    bt_host_ack(h);
    uint8_t ack[]={5,0xff,6,0,64+i,0,0,0,0,0};
    feed(h,1,ack,sizeof(ack));
    assert(!h->open);
    ack[1]=id;
    feed(h,1,ack,sizeof(ack));
}
static void test_input_cache(void) {
    uint32_t first=11;
    assert(controls_only(&first,5,5));
    assert(!controls_only(NULL,5,5));
    assert(!controls_only(&first,6,5)); // full + prefix drain or failed IN

    pad_t held=NEUTRAL;
    held.buttons=1;
    motion_t m={.yaw=27};
    input_cache_t sent={5,held,m};
    assert(!input_pending(&sent,5,held,&m));
    assert(input_pending(&sent,6,held,&m));     // next identical DS3 sample
    assert(input_pending(&sent,5,NEUTRAL,&m));  // remap or loss of link
    assert(input_pending(&sent,0,held,&m));     // USB-only bench
    m.yaw=0;
    assert(input_pending(&sent,5,held,&m));     // motion cleared
}

static void test_signaling_capacity(void) {
    // Largest echo fitting signal_reply's 680-byte command. Preserve
    // upstream flow-control headroom with a partially occupied queue.
    struct bt_host h={0};
    uint8_t echo[684]={0xa8,2,1,0,8,1,0xa4,2};
    for (unsigned i=0;i<10;i++) assert(bt_host_queue(&h,2,echo,1));
    for (size_t i=0;i<sizeof(echo);i+=27) {
        size_t n=sizeof(echo)-i;
        assert(bt_host_receive(&h,i?1:2,echo+i,n<27?n:27));
    }
    assert(h.count==36 && h.queue[10].data[4]==9);
    assert(!bt_host_queue(&h,2,echo,1));
}

static unsigned prefixes;
static size_t available;
static size_t room(void *ctx){return available;}
static void preview(void *ctx,const uint8_t *p,size_t n) {
    uint8_t r[DS3_BYTES];
    assert(n==sizeof(r) && p[0]==CONTROL_TAG);
    memcpy(r,p,n);
    assert(unpack_controls(r)==pending_radio.first_us);
    pad_t out;
    assert(map_ds3(&out,r,n));
    assert(out.buttons==1 && out.x==22 && out.ry==47 && out.l2==8 && out.r2==233);
    prefixes++;
}
static void test_controls(void) {
    struct bt_host h={.open=true,.rx_space=room,.rx_data=preview};
    uint8_t b[27]={50,0,65,0,0xa1,1,[8]=64,[11]=22,[14]=47,[23]=8,[24]=233};
    pending_radio.first_us=0xfffffff0;
    available=2*DS3_BYTES;
    assert(bt_host_receive(&h,2,b,sizeof(b)));
    h.led_confirmed=true;
    assert(bt_host_receive(&h,2,b,sizeof(b)));
    SET(LED_READY,1);
    available--;
    assert(bt_host_receive(&h,2,b,sizeof(b)));
    available++;
    assert(bt_host_receive(&h,2,b,sizeof(b)-1));
    for (unsigned j=0;j<=6;j++) {
        uint8_t saved=b[j];
        b[j]=0xff;
        (void)bt_host_receive(&h,2,b,sizeof(b));
        b[j]=saved;
    }
    SET(COMPLETE_ONLY,1);
    assert(bt_host_receive(&h,2,b,sizeof(b)));
    SET(COMPLETE_ONLY,0);
    assert(!prefixes);
    assert(bt_host_receive(&h,2,b,sizeof(b)));
    assert(prefixes==1 && h.used==27 && GET(INPUTS)==0);
    // An abandoned prefix cannot establish a connection or advance counts.
    SET(LED_READY,0);
}

int main(void) {
    uint8_t mode[60]={1,NORMAL};
    assert(valid_delivery(mode,32) && valid_delivery(mode,60));
    mode[1]=BETA; assert(valid_delivery(mode,32));
    mode[59]=1; assert(!valid_delivery(mode,60));
    mode[1]=3; assert(!valid_delivery(mode,32) && !valid_delivery(mode,2));
    binding_t bnd={.tag="DS3BIND1",.peer={1},.scale={510,510,510,115,115,115},.crc=7};
    assert(valid_binding(&bnd,7) && !valid_binding(&bnd,6));
    bnd.scale[3]=0; assert(!valid_binding(&bnd,7));
    test_controls();
    test_signaling_capacity();
    test_input_cache();
    struct bt_host h={.rx_data=accept,.rx_space=space};
    uint8_t input[50]={0xa1,1,0,0x30,0x40,1,0,128,255,1,2};
    input[19]=80;input[20]=190;
    assert(!bt_host_receive(&h,1,input,1));
    feed(&h,65,input,sizeof(input));
    assert(!GET(INPUTS));
    configure(&h,0); assert(!h.open);
    configure(&h,1); assert(h.open && h.count==1);
    uint8_t want[]={6,0,0x80,0,0x53,0xf4,0x42,3,0,0};
    assert(h.queue[h.head].len==sizeof(want) && !memcmp(h.queue[h.head].data,want,sizeof(want)));
    bt_host_ack(&h);
    feed(&h,65,input,sizeof(input)-1);
    assert(!GET(INPUTS));
    feed(&h,65,input,sizeof(input));
    assert(GET(INPUTS)==1 && pad.buttons==4097 && pad.hat==1);
    assert(h.count==2 && h.queue[h.head].data[4]==0x52 && h.queue[h.head].data[15]==2);
    assert(pad.x==128 && pad.y==255 && pad.rx==1 && pad.ry==2 && pad.l2==80 && pad.r2==190);
    ds4_t wire=ds4_encode(pad,63);
    assert(wire.x==128 && wire.y==255 && wire.rx==1 && wire.ry==2);
    assert(wire.l2==80 && wire.r2==190 && wire.face_hat==0x21);
    assert(wire.buttons==0 && wire.ps_counter==0xfd);
    assert(ds4_encode(NEUTRAL,64).ps_counter==0);
    assert(!GET(LED_READY));
    uint8_t result=1;
    bt_host_ack(&h); bt_host_ack(&h);
    feed(&h,64,&result,1);
    assert(!GET(LED_READY) && !h.led_sent);
    feed(&h,65,input,sizeof(input));
    assert(!GET(LED_READY) && h.count==2);
    result=0;
    feed(&h,64,&result,1);
    assert(!GET(LED_READY));
    feed(&h,65,input,sizeof(input));
    assert(GET(LED_READY));
    uint8_t out[]={5,1,0,0,42,124};
    uint16_t motors=0;
    assert(!ds4_motors(0,out,5,&motors));
    assert(ds4_motors(0,out,6,&motors) && motors==0x7c01);
    SET(MOTOR_PENDING,0x10000|motors);
    bt_host_grant(&h);
    assert(GET(MOTOR_PENDING)); // LED packet still in flight
    bt_host_ack(&h); bt_host_ack(&h); bt_host_grant(&h);
    uint8_t *msg=h.queue[h.head].data;
    assert(h.count==2 && msg[8]==1 && msg[10]==124 && msg[15]==2);
    assert(msg[11]==0xff && msg[12]==DS3_TRIM && GET(MOTOR_ON)==1);
    out[1]=2;
    assert(!ds4_motors(5,out+1,5,&motors));
    out[1]=1; out[4]=out[5]=0;
    assert(ds4_motors(5,out+1,5,&motors) && !motors);
    SET(MOTOR_PENDING,0x10000);
    bt_host_ack(&h); bt_host_ack(&h); bt_host_grant(&h);
    msg=h.queue[h.head].data;
    assert(!msg[8] && !msg[10] && GET(MOTOR_TX)==2 && !GET(MOTOR_PENDING));
    // Every output sets the full LED mask, even rumble refresh and stop.
    for (int i=0;i<3;i++) {
        uint16_t motor=i==1 ? 0x7c01 : 0;
        SET(MOTOR_PENDING,OUTPUT_VALID | motor | (i<2 ? OUTPUT_TURBO : 0));
        bt_host_ack(&h); bt_host_ack(&h); bt_host_grant(&h);
        msg=h.queue[h.head].data;
        assert(msg[15]==(i<2?6:2) && msg[8]==(motor&1) && msg[10]==motor>>8);
    }
    assert(GET(MOTOR_ON)==2);
    for(unsigned hz=1;hz<=10;hz++) {
        SET(MOTOR_PENDING,OUTPUT_VALID | (hz<<OUTPUT_RATE_SHIFT) | 0x7c01);
        bt_host_ack(&h); bt_host_ack(&h); bt_host_grant(&h);
        msg=h.queue[h.head].data;
        unsigned total=0;
        for (int n=1;n<=4;n++) if(msg[15]&(1<<n)) total+=n;
        assert(total==hz && !(msg[15]&~30) && msg[8]==1 && msg[10]==124);
    }
    puts("PASS all ten LED sums preserve both motor bytes");
    puts("PASS LED 1 connection and LED 2 Turbo survive motor updates");
    gyro_t gyro={0};
    for (int i=0;i<100;i++) assert(yaw_rate(&gyro,5)==0);
    for (int i=0;i<64;i++) assert(yaw_rate(&gyro,500)==0);
    assert(yaw_rate(&gyro,377)==1440 && yaw_rate(&gyro,623)==-1440);
    uint8_t raw[49]={[41]=2,107,1,131,1,140,1,121};
    motion_t m=motion_decode(&gyro,raw);
    assert(m.accel[0]==8192 && m.accel[1]==8192 && m.accel[2]==8192);
    assert(scale_g(1023,1)==32767 && scale_g(-1023,1)==-32768);
    ds4_motion(&wire,&m,16);
    assert(wire.reserved[0]==3 && wire.reserved[5]==0xa0 && wire.reserved[6]==5);
    assert(wire.reserved[9]==0 && wire.reserved[10]==32);
    puts("PASS USB motor paths, ACL flow, trim, stop, motion scale, yaw and timestamps");
    uint8_t disconnect[]={6,1,4,0,65,0,0x81,0};
    feed(&h,1,disconnect,sizeof(disconnect));
    assert(!h.open);
    feed(&h,65,input,sizeof(input));
    assert(GET(INPUTS)==3);
    uint8_t b[49]={1};
    const int bits[]={14,13,15,12,10,11,8,9,0,3,1,2,16};
    for (unsigned i=0;i<13;i++) {
        b[2+bits[i]/8]=1<<(bits[i]%8);
        assert(map_ds3(&pad,b,sizeof(b)) && pad.buttons==(1<<i));
        const unsigned usb_bit[]={5,6,4,7,8,9,10,11,12,13,14,15,16};
        wire=ds4_encode(pad,0);
        unsigned packed=wire.face_hat | (wire.buttons<<8) | (wire.ps_counter<<16);
        assert(packed==(8u | (1u<<usb_bit[i])));
        b[2+bits[i]/8]=0;
    }
    puts("PASS HID channel setup, F4, ACL reassembly, bad reports, 13 buttons, analog, hat, disconnect");
}
