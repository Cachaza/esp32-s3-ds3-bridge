// SPDX-License-Identifier: AGPL-3.0-or-later
// Private two-radio bench. Neither role supports paging, USB HID or NVS.
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "esp_system.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "hal/temperature_sensor_ll.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "radio.h"
#include "spp_packet.h"
#include "bt_br/bt_rx.h"
#include "binding.h"
#include "trace.h"
#include "timing.h"
#include "links.h"

#ifdef STUDIO_BINDING
binding_t studio_binding;
#endif
uint32_t trace[TRACE_COUNT],input_us[TIMING_SLOTS];
radio_time_t pending_radio,input_radio[TIMING_SLOTS];
extern int16_t phy_get_tsens_value(void);

enum { SLOT=SCHED_SLOT_US*US, FRAME=2*SLOT, SYNC_FRAMES=32, // 40 ms train, 16 two-frame attempts
       CONFIRM_FRAMES=4*SCHED_REVISIT_FRAMES, // four chances before returning to ID scan
       ACQUIRE_US=2000000, // allows both serial commands and PHY calibrations
       MAX_US=ACQUIRE_US+RUN_FRAMES*SCHED_FRAME_US+100000, // startup + run + guard
       GAIN=26 }; // same initial gain as the S3 page scanner

static struct packet pkt;
static air_link links[SCHED_LINKS];
static unsigned count,period,lap,uap,late,syncs,silence,peak;
static uint8_t ac[68],bits[400];
static bool emulating,joining;
static unsigned join_frames;
static int64_t deadline;
static TaskHandle_t supervisor;
static int result;
static int stop,ready;
static unsigned min_lead=UINT32_MAX;
static bool stopping(void) {
    return __atomic_load_n(&stop,__ATOMIC_RELAXED) || esp_timer_get_time()>=deadline;
}
static unsigned mhz(unsigned clock) {
    return 2402+bt_hop_connection(((uap&15)<<24)|lap,clock);
}
static int send_at(uint64_t at,unsigned next) {
    if (stopping()) return -ECANCELED;
    if (radio_now()+RADIO_LEAD_US*US>at) return -ETIME;
    return radio_send(at,next);
}

// Both ends know a fresh test LAP. The emulator answers that ID on a
// separate hop one frame later. Clock zero starts four frames after ID.
static int acquire(uint64_t *epoch,uint64_t limit) {
    unsigned beacon=mhz(0),answer=mhz(2);
    int rc=radio_tune(emulating ? beacon : answer);
    if (rc) return rc;
    uint64_t start=radio_now();
    uint64_t until=emulating ? limit : start+SYNC_FRAMES*FRAME;
    unsigned attempt=0;
    while (!stopping() && radio_now()<until) {
        uint64_t at=start+(1+2*attempt++)*FRAME;
        if (!emulating) {
            if ((rc=radio_stage(ac,sizeof ac,beacon))) return rc;
            rc=send_at(at,answer);
            if (rc==-ETIME) continue;
            if (rc) return rc;
        }
        const uint32_t *words;
        uint64_t t0;
        rc=radio_capture(RADIO_SCAN_SAMPLES,emulating ? 0 : at+FRAME-48*US,&words,&t0,NULL,NULL);
        if (rc==-ETIMEDOUT) continue;
        if (rc) return rc;
        struct bt_rx_detect d;
        bt_rx_scan_fast(words,RADIO_SCAN_SAMPLES,lap,&d);
        if (!d.found || d.errors>5 || d.sample<4*SPS) continue;
        if (emulating) {
            at=t0+(d.sample-4*SPS)*RADIO_SAMPLE;
            if ((rc=radio_stage(ac,sizeof ac,answer))) return rc;
            rc=send_at(at+FRAME,mhz(0));
            if (rc==-ETIME) continue;
            if (rc) return rc;
        }
        *epoch=at+4*FRAME;
        return 0;
    }
    return -ETIMEDOUT;
}

#include "window.h"

static int listen_at(uint64_t at,unsigned clock,unsigned address) {
    if (radio_now()+2*LEAD_SAMPLES*RADIO_SAMPLE>=at) return -ETIME;
    struct window w;
    uint64_t t0;
    begin_packet(address,clock);
    return radio_stream(false,HEAD_SAMPLES+2*LEAD_SAMPLES,at-2*LEAD_SAMPLES*RADIO_SAMPLE,
                        &t0,NULL,feed,&w);
}

static void accept_packet(air_link *l) {
    uint8_t llid=0,*data=NULL;
    size_t size=0;
    bool valid=pkt.h.type!=BT_TYPE_DH1 || packet_payload(&pkt,&llid,&data,&size);
    air_accept(l,emulating,pkt.h,valid,llid,data,size);
}

static int transmit(air_link *l,uint64_t at,unsigned c) {
    struct bt_header h;
    const struct bt_acl *a=air_head(l,&h,emulating);
    size_t n=bt_encode_packet(lap,uap,(c>>1)&63,&h,NULL,a?a->llid:0,
                              a?a->data:NULL,a?a->len:0,bits);
    int rc=radio_stage(bits,n,mhz(c));
    if (rc) return rc;
    uint64_t now=radio_now();
    unsigned lead=now>=at ? 0 : (at-now)/US;
    if (lead<min_lead) min_lead=lead;
    rc=send_at(at,mhz(c+2));
    if (!rc) { l->tx++; l->sent=a!=NULL; }
    return rc;
}

#include "join.h"

static int trial(void) {
    if (joining) return join_trial();
    sched_t s;
    sched_init(&s);
    for (unsigned i=0;i<count;i++) air_init(links+i,i+1,emulating,period);
    bt_id_packet(lap,ac);
    radio_gain(GAIN);
    uint64_t epoch;
    uint64_t limit=radio_now()+ACQUIRE_US*US;
    int rc;
acquiring:
    rc=acquire(&epoch,limit);
    if (rc) return rc;
    for (unsigned f=0;f<RUN_FRAMES && !stopping();f++) {
        // A lost ID answer leaves the emulator following an empty clock.
        // Return to the same train only before processing any traffic.
        if (emulating && f==CONFIRM_FRAMES && !links[0].rx) goto acquiring;
        uint64_t at=epoch+f*FRAME;
        unsigned c=4*f;
        if (emulating) {
            if ((rc=radio_tune(mhz(c)))) return rc;
            rc=listen_at(at,c,1);
            if (rc==-ETIMEDOUT || rc==-ETIME) { late++; continue; }
            if (rc) return rc;
            if (!pkt.found) { silence++; continue; }
            unsigned i=pkt.h.lt_addr-1;
            if (i>=count || f<i*JOIN_FRAMES) continue;
            int shift=pkt.shift*RADIO_SAMPLE;
            epoch+=shift;
            air_link *l=links+i;
            l->frame=f;
            accept_packet(l);
            air_generate(l,f);
            rc=transmit(l,at+shift+SLOT,c+2);
            if (rc==-ETIME) { late++; continue; }
            if (rc) return rc;
        } else {
            if (!(f%JOIN_FRAMES) && f/JOIN_FRAMES<count)
                sched_connect(&s,f/JOIN_FRAMES,f);
            int i=sched_next(&s,f);
            if (i<0) continue;
            air_link *l=links+i;
            l->frame=f;
            rc=transmit(l,at,c);
            if (rc==-ETIME) { late++; l->ack=false; sched_report(&s,SCHED_LATE); continue; }
            if (rc) return rc;
            rc=listen_at(at+SLOT,c+2,l->address);
            if (rc && rc!=-ETIMEDOUT && rc!=-ETIME) return rc;
            if (rc || !pkt.found) {
                if (rc) late++;
                silence++;
                l->ack=false; // never acknowledge an unheard new fragment
                sched_report(&s,SCHED_SILENT);
            } else {
                accept_packet(l);
                sched_report(&s,SCHED_HEARD);
            }
        }
    }
    if (stopping()) return -ECANCELED;
    for (unsigned i=0;i<count;i++) {
        const air_link *l=links+i;
        if (l->invalid) return -EBADMSG;
        if (emulating ? !l->led || !l->generated : !l->host.led_confirmed || !l->reports)
            return -ENOTCONN;
    }
    return 0;
}

static void worker(void *arg) {
    bt_dh_init();
    result=radio_init(0);
    if (!result) {
        __atomic_store_n(&ready,1,__ATOMIC_RELEASE);
        result=radio_sleep_enable();
        if (!result) { result=trial(); radio_sleep_disable(); }
    }
    xTaskNotifyGive(supervisor);
    vTaskDelete(NULL);
}

void app_main(void) {
    setvbuf(stdin,NULL,_IONBF,0);
    setvbuf(stdout,NULL,_IONBF,0);
    gpio_set_direction(GPIO_NUM_0,GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_0,GPIO_PULLUP_ONLY);
    char cmd[32];
    unsigned used=0;
    for (;;) {
        int ch=getchar();
        if (ch==EOF) { clearerr(stdin); vTaskDelay(1); continue; }
        if (ch!='\n') { if (used<sizeof cmd-1) cmd[used++]=ch; continue; }
        cmd[used]=0;
        used=0;
        if (!strcmp(cmd,"?")) printf("AIR idle v1\n");
        char role,tail;
        bool extended=!strncmp(cmd,"LONG ",5);
        if (sscanf(cmd,extended?"LONG %6x %2x%c":"JOIN %6x %2x%c",&lap,&uap,&tail)==2 &&
            lap && lap<=0xffffff &&
            uap<=255 && (lap>>6)!=(BT_LAP_GIAC>>6)) {
            joining=emulating=true;
            join_frames=extended ? GUEST_FRAMES : RUN_FRAMES;
            count=1;
            break;
        }
        if (sscanf(cmd,"AIR %c %1u %2u %6x%c",&role,&count,&period,&lap,&tail)!=4 ||
            (role!='E' && role!='C') || !(count==1 || count==2 || count==4) ||
            !(period==NORMAL_FRAMES || period==FAST_FRAMES) || lap<0x100000 ||
            lap>0xffffff || (lap>>6)==(BT_LAP_GIAC>>6)) continue;
        emulating=role=='E';
        uap=(lap>>8)&255;
        break;
    }
    supervisor=xTaskGetCurrentTaskHandle();
    SET(COMPLETE_ONLY,1);
    deadline=esp_timer_get_time()+MAX_US;
    if (joining) deadline+=(join_frames-RUN_FRAMES)*SCHED_FRAME_US;
    printf("AIR starting\n");
    // Match the upstream S3 radio task priority, core and stack.
    if (xTaskCreatePinnedToCore(worker,"air",8192,NULL,21,NULL,1)!=pdPASS) esp_restart();
    int max_temp=0;
    while (!ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(50))) {
        // Two 50 ms supervisor ticks allow a stopped worker to exit,
        // well beyond the driver's 20 ms capture timeout.
        if (esp_timer_get_time()>=deadline+100000) esp_restart();
        int temp=__atomic_load_n(&ready,__ATOMIC_ACQUIRE)
            ? 10*phy_get_tsens_value()-temperature_sensor_ll_load_calib_param() : 0;
        if (temp>max_temp) max_temp=temp;
        if (temp>=600 || !gpio_get_level(GPIO_NUM_0) || esp_timer_get_time()>=deadline)
            __atomic_store_n(&stop,1,__ATOMIC_RELAXED);
    }
    if (joining) {
        printf("AIR JOIN channel=%u windows=%u syncs=%u peak=%u rx=%u tx=%u retries=%u complete=%u late=%u\n",
               mhz(0),silence,syncs,peak,links[0].rx,links[0].tx,links[0].retries,links[0].generated,late);
        printf("AIR end rc=%d temp10=%d\n",result,max_temp);
        vTaskDelay(pdMS_TO_TICKS(100));
        esp_restart();
    }
    for (unsigned i=0;i<count;i++) {
        air_link *l=links+i;
        printf("AIR id=%u tx=%u rx=%u bad=%u dup=%u retry=%u open=%u led=%u gen=%u miss=%u reports=%u first=%u last=%u age_sum=%u age_max=%u invalid=%u\n",
               l->address,l->tx,l->rx,l->bad,l->dup,l->retries,emulating?l->enabled:l->host.open,
               emulating?l->led:l->host.led_confirmed,l->generated,l->missed,l->reports,l->first,l->final,l->age_sum,l->age_max,l->invalid);
    }
    printf("AIR end rc=%d late=%u silent=%u sync=%u peak=%u lead=%u temp10=%d\n",result,late,silence,syncs,peak,min_lead,max_temp);
    vTaskDelay(pdMS_TO_TICKS(100)); // drain the serial summary before reset
    esp_restart();
}
