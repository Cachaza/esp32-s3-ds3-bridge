set -eu
dest=.local/endpoint.c
cat > "$dest" <<'EOF'
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ds4.h"
#include "input_cache.h"
#include "trace.h"
#include "timing.h"
uint32_t trace[TRACE_COUNT];
static uint32_t clock_us;
static bool ready=true, reject=false;
static uint8_t packet[64];
static int calls;
static uint32_t esp_timer_get_time(void){return clock_us;}
static bool tud_hid_ready(void){return ready;}
static bool tud_hid_report(uint8_t id, const void *buf, size_t n) {
    assert(n==63 && id==1 && ready);
    if(reject)return false;
    ++calls;
    packet[0]=id; memcpy(packet+1,buf,n);
    ready=false;
    return true;
}
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_8BIT 2
#define heap_caps_get_free_size(x) (x)
#define heap_caps_get_minimum_free_size(x) (x)
#define heap_caps_get_largest_free_block(x) (x)
EOF
sed -n '/^uint32_t input_us/,/^radio_time_t pending_radio/p' main/main.c >> "$dest"
sed -n '/^static radio_sample_t radio_flight/,/^static ds4_t last;/p; /^void usb_update(/,/^}/p' main/usb.c >> "$dest"
cat >> "$dest" <<'EOF'
static void complete(void) {
    ready=true;
    clock_us+=91;
    tud_hid_report_complete_cb(0,packet,sizeof(packet));
}
int main(void) {
    pad_t held=NEUTRAL; held.buttons=1;
    motion_t m={.yaw=5};
    input_us[1]=0xfffffff0; SET(MAPPED,1); clock_us=0xfffffff8;
    reject=true; usb_update(held,&m,clock_us,NULL); assert(!calls);
    reject=false; usb_update(held,&m,clock_us,NULL); assert(calls==1);
    usb_update(held,&m,clock_us,NULL); assert(calls==1);
    complete();
    usb_update(held,&m,clock_us,NULL); assert(calls==1);
    sample_t samples[3];
    assert(timing_read(0xd5,(void*)samples,47)==0);
    assert(timing_read(0xd5,(void*)samples,48)==48);
    assert(samples[1].id==1 && samples[1].submitted-samples[1].received==8 && samples[1].completed-samples[1].received==99);
    for(int i=2;i<=513;i++){
        clock_us+=22000;
        SET(MAPPED,i); input_us[i%TIMING_SLOTS]=clock_us;
        usb_update(held,&m,clock_us,NULL);
        assert(calls==i);
        complete();
        for(int j=0;j<21;j++)usb_update(held,&m,clock_us,NULL);
        assert(calls==i);
    }
    motion_t z={0};
    usb_update(NEUTRAL,&z,clock_us,NULL); assert(calls==514);
    ready=true; // previous transfer failed without successful completion
    usb_update(NEUTRAL,&z,clock_us,NULL); assert(calls==515);
    complete();
    usb_update(NEUTRAL,&z,clock_us,NULL); assert(calls==515);
    assert(!packet[6] && packet[5]==8 && packet[1]==128);
    uint32_t fields[6];
    assert(timing_read(0xd6,(void*)fields,24)==24 && fields[0]==514 && fields[1]==513);
    assert(history[0].id==513 && history[1].id==511 && history[2].id==512);
    uint32_t first=clock_us;
    usb_update(held,&m,clock_us,&first); assert(calls==516); complete();
    usb_update(held,&m,clock_us,&first); assert(calls==516);
    assert(completed_id==513);
    input_radio[514%TIMING_SLOTS]=(radio_time_t){first,first+11250,390,4,2};
    clock_us=first+11254;
    input_us[514%TIMING_SLOTS]=clock_us;
    SET(MAPPED,514);
    usb_update(held,&m,clock_us,NULL); assert(calls==517); complete();
    radio_sample_t stamps[3];
    assert(timing_read(0xd7,(void*)stamps,60)==60 && stamps[1].id==514);
    assert(stamps[1].controls_us==91 && stamps[1].radio.fragments==2);
    first=clock_us;
    usb_update(NEUTRAL,&z,clock_us,&first); complete();
    // Discarded continuation, then a different full report arrives.
    SET(MAPPED,515);
    input_radio[515%TIMING_SLOTS].first_us=first+22500;
    usb_update(held,&m,clock_us,NULL); complete();
    assert(radio_history[2].controls_us==UINT32_MAX && completed_id==515);
    SET(MAPPED,516);
    usb_update(NEUTRAL,&z,clock_us,&first); assert(!ready); complete();
    assert(completed_id==516);
    SET(MAPPED,517);
    usb_update(held,&m,clock_us,NULL); assert(!ready);
    ready=true; // full transfer failed, newer prefix must not suppress retry
    usb_update(NEUTRAL,&z,clock_us,&first); assert(!ready); complete();
    assert(completed_id==517);
    // Turbo transitions share a wireless sample ID. Verify that the
    // endpoint cache forwards each edge once, even after a busy tick.
    assert(calls==522);
    int before=calls;
    pad_t r1=held;
    r1.buttons|=1u<<5;
    usb_update(r1,&m,clock_us,NULL); assert(calls==before+1 && packet[6]==2);
    usb_update(held,&m,clock_us,NULL); assert(calls==before+1); // busy
    complete();
    usb_update(held,&m,clock_us,NULL); assert(calls==before+2 && packet[6]==0);
    complete();
    usb_update(held,&m,clock_us,NULL); assert(calls==before+2);
    usb_update(r1,&m,clock_us,NULL); assert(calls==before+3 && packet[6]==2);
    complete();
    assert(completed_id==517 && (packet[5]&32));
    puts("PASS USB R1 edges between wireless reports, busy retry and duplicate suppression");
    SET(MAPPED,0);
    usb_update(held,&m,clock_us,NULL); complete(); usb_update(held,&m,clock_us,NULL);
    assert(calls==before+5);
    puts("PASS simulated TinyUSB busy, rejected and failed transfers, completion, timestamp wrap, 513 identical fresh reports, repeated ticks, neutral retry and synthetic inputs");
}
EOF
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink -Itests "$dest" -o .local/endpoint
.local/endpoint
