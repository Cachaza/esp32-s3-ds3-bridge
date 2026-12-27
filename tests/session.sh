set -eu
d=.local
cat > "$d/session.c" <<'EOF'
#include <stdio.h>
#include <assert.h>
#include "pad.h"
#include "controls.h"
#include "motion.h"
#include "trace.h"
#include "settings.h"
uint32_t trace[TRACE_COUNT];
typedef struct { int class_of_device,discoverable,tx_power,rx_buffer_size,tx_buffer_size; const char *device_name; } classic_spp_config_t;
typedef struct { int rx_packets,tx_packets,crc_errors,late_slots; } classic_spp_stats_t;
#define CLASSIC_SPP_CONFIG_DEFAULT() ((classic_spp_config_t){0})
#define ESP_OK 0
#define GPIO_NUM_0 0
typedef unsigned TickType_t;
static int64_t t=500;
static int step,mounts,full,early_seen,neutral,stopped;
static int classic_spp_start(classic_spp_config_t *c){return 0;}
static bool classic_spp_is_connected(void){return true;}
static void classic_spp_get_stats(classic_spp_stats_t *s){}
static void classic_spp_stop(void){stopped++;}
static int gpio_get_level(int pin){return step!=9;}
static int command(bool l){return 0;}
static int phy_get_tsens_value(void){return 40;}
static int temperature_sensor_ll_load_calib_param(void){return 0;}
static int64_t esp_timer_get_time(void){return t;}
static void restart(bool pause){assert(pause);}
static unsigned xTaskGetTickCount(void){return t/1000;}
static void vTaskDelay(int ticks){t+=ticks*1000;}
#define pdMS_TO_TICKS(n) (n)
uint32_t settings_version(void){return 0;}
profile_t settings_current(void){return DEFAULT_PROFILE;}
void settings_commit(void){}
static void usb_start(void){mounts++;assert(step==2);}
static void usb_stop(void){assert(stopped);}
static int classic_spp_read(uint8_t *r,size_t n,int wait){
    if (!wait)return 0;
    step++;
    assert(step<=9);
    t+=11250;
    uint8_t sample[49]={1,[6]=128,128,128,128,[30]=5,[41]=2,107,1,131,1,140,1,121};
    if(step==2 || step==7){
        SET(LED_READY,1);
        memcpy(r,sample,49);
        return 49;
    }
    if(step==5) t+=100000; // first fragments alone must not extend liveness
    memset(r,0,49);
    sample[3]=64;
    sample[6]=240;
    pack_controls(r,sample,t);
    return 49;
}
void settings_sample(bool live,uint8_t bat,bool cal,pad_t raw,pad_t out,int16_t yaw,uint32_t count){
    assert(bat==5 && count==(step<7?1:2));
    assert(live==(step!=5 && step!=6));
}
static void usb_update(pad_t p,const motion_t *m,int64_t now,const uint32_t *early){
    if(step==3 || step==4 || step==8) {
        assert(early && *early==t && p.buttons==1 && p.x==240);
        assert(m->raw[3]==377 && GET(MAPPED)==(step==8?2:1));
        early_seen++;
    } else {
        assert(!early && p.x==128 && !p.buttons);
        if(step==2 || step==7){full++;assert(m->raw[3]==377);}
        else {assert(m->raw[3]==0);neutral++;}
    }
}
EOF
sed -n '/^enum { MAINTENANCE/p; /^static void feedback(/,/^void app_main(void)/p' main/main.c |sed '/^void app_main/d' >> "$d/session.c"
cat >> "$d/session.c" <<'EOF'
int main(void){
    session(true,true,true);
    assert(stopped==1 && mounts==1 && early_seen==3 && full==2 && neutral==3 && GET(MAPPED)==2);
    puts("PASS early controls gated by full input, last motion preserved, abandoned prefixes time out, neutral, resumed input and BOOT");
}
EOF
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink -Itests "$d/session.c" -o "$d/session"
"$d/session"
