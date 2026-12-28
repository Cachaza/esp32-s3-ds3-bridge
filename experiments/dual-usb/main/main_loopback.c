// SPDX-License-Identifier: AGPL-3.0-or-later
// Generate clean BR waveforms in RAM. No radio, physical peer, USB or NVS.
#include <stdio.h>
#include <string.h>
#include "scheduler.h"
#include "bt_br/bt_gfsk.h"
#include "bt_br/bt_host.h"
#include "spp_packet.h"
#include "ds4.h"
#include "timing.h"
#include "trace.h"
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#define cycles() esp_cpu_get_cycle_count()
#else
#define cycles() 0u
#endif

uint32_t trace[TRACE_COUNT], input_us[TIMING_SLOTS];
radio_time_t pending_radio, input_radio[TIMING_SLOTS];

// Match the 1024-report single-pad capture. A full DH1 consists of 126
// access/header symbols and 30 bytes (payload header + 27 data + CRC).
enum { REPORTS=1024, SYMBOLS=126+30*8, SAMPLES=LEAD_SAMPLES+SYMBOLS*SPS+SPS,
       LAP=0x345678, UAP=0x12 };
static uint32_t samples[SAMPLES] __attribute__((aligned(16)));
static uint8_t bits[400], ac[68];
static struct bt_gfsk_tx tx;
static struct packet rx;
struct peer {
    struct bt_host host;
    uint8_t raw[54];
    ds4_t out;
    unsigned fragments, reports;
    bool bad;
};
static struct peer peers[SCHED_LINKS];

static size_t space(void *ctx) { return 49; }
static void receive(void *ctx,const uint8_t *p,size_t n) {
    struct peer *pad=ctx;
    pad_t mapped;
    if (n!=49 || memcmp(p,pad->raw+5,49) || !map_ds3(&mapped,p,n)) {
        pad->bad=true;
        return;
    }
    pad->out=ds4_encode(mapped,pad->reports++);
}

#define CHECK(expr) do { if (!(expr)) { printf("BENCH failed line=%d check=%s\n",__LINE__,#expr); return false; } } while (0)
static bool simulate(unsigned count) {
    sched_t sched;
    sched_init(&sched);
    memset(peers,0,sizeof peers);
    for (unsigned i=0;i<count;i++) {
        struct peer *pad=&peers[i];
        pad->host=(struct bt_host){.ctx=pad,.open=true,.led_sent=true,.rx_space=space,.rx_data=receive};
        CHECK(sched_connect(&sched,i,0));
    }
    uint64_t sum=0;
    uint32_t peak=0;
    unsigned slots=count*2*REPORTS;
    for (unsigned frame=0;frame<slots;frame++) {
        // Generate independently from the expected round-robin order.
        unsigned i=frame%count, half=(frame/count)&1, number=frame/(2*count);
        struct peer *pad=&peers[i];
        uint8_t *raw=pad->raw;
        if (!half) {
            uint8_t src[54]={50,0,65,0,0xa1,1,[8]=4u<<(i%2),[11]=number,[12]=i,
                             [13]=number>>8,[14]=128,[23]=number+i,[24]=255-i,
                             [51]=number,[52]=number>>8,[53]=i};
            memcpy(raw,src,sizeof src);
        }
        // Each reply is one slot after its poll. Vary whitening across frames.
        uint8_t seed=(2*frame+1)&63;
        struct bt_header h={.type=BT_TYPE_DH1,.flow=1,.arqn=1,.seqn=!half,.lt_addr=i+1};
        size_t n=bt_encode_packet(LAP,UAP,seed,&h,NULL,half?1:2,raw+27*half,27,bits);
        CHECK(n==SYMBOLS);
        uint32_t *signal=samples+LEAD_SAMPLES-8;
        bt_gfsk_tx_synth(&tx,bits,n,0,signal);
        // DAC words have I low. ADC words have Q low.
        for (size_t j=0;j<n*SPS;j++) signal[j]=((signal[j]&1023)<<10)|((signal[j]>>10)&1023);

        uint32_t begin=cycles();
        int id=sched_next(&sched,frame);
        CHECK(id==(int)i);
        struct peer *dest=&peers[id];
        packet_begin(&rx,ac,id+1,UAP,seed);
        memset(rx.raw,0,sizeof rx.raw);
        packet_feed(&rx,samples,0,SAMPLES);
        CHECK(rx.found && rx.h.type==BT_TYPE_DH1 && rx.h.seqn==!half);
        uint8_t llid,*data;
        size_t size;
        CHECK(packet_payload(&rx,&llid,&data,&size) && size==27 && llid==(half?1:2));
        CHECK(bt_host_receive(&dest->host,llid,data,size));
        CHECK(sched_report(&sched,SCHED_HEARD)==SCHED_NONE);
        uint32_t elapsed=cycles()-begin;
        sum+=elapsed;
        if (elapsed>peak) peak=elapsed;
        dest->fragments++;
        CHECK(!dest->bad && dest->reports==number+half);
        if (half) {
            CHECK(dest->out.x==(uint8_t)number && dest->out.y==i && dest->out.rx==number>>8);
            CHECK(dest->out.buttons==(1u<<(i%2)) && dest->out.ps_counter==(uint8_t)(number<<2));
        }
#ifdef ESP_PLATFORM
        // Let the idle task run after every 64 whitening phases.
        if ((frame&63)==63) vTaskDelay(1);
#endif
    }
    for (unsigned i=0;i<count;i++) CHECK(peers[i].reports==REPORTS && peers[i].fragments==2*REPORTS);
    printf("BENCH pads=%u reports_each=%u dh1=%u avg_cycles=%u max_cycles=%u\n",
           count,REPORTS,slots,(unsigned)(sum/slots),(unsigned)peak);
    return true;
}

bool run_loopback(void) {
    memset(trace,0,sizeof trace);
    bt_dh_init();
    bt_id_packet(LAP,ac);
    CHECK(bt_gfsk_tx_init(&tx,SPS,0.32f,0.5f,1)==0);
    printf("BENCH RAM only, peer_bytes=%u\n",(unsigned)sizeof(struct peer));
    CHECK(simulate(2) && simulate(4));
#ifdef ESP_PLATFORM
    printf("BENCH internal_min_free=%u stack_min_free=%u\n",
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    return true;
}
#ifndef ESP_PLATFORM
int main(void) { return run_loopback() ? 0 : 1; }
#endif
