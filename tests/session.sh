set -eu
d=.local
cat > "$d/session.c" <<'EOF'
#include <stdio.h>
#include <assert.h>
#include "pad.h"
#include "ds4.h"
#include "controls.h"
#include "motion.h"
#include "idle.h"
#include "trace.h"
#include "settings.h"
#include "actions.h"
uint32_t trace[TRACE_COUNT];
typedef struct { int class_of_device,discoverable,tx_power,rx_buffer_size,tx_buffer_size; const char *device_name; } classic_spp_config_t;
typedef struct { int rx_packets,tx_packets,crc_errors,late_slots; } classic_spp_stats_t;
#define CLASSIC_SPP_CONFIG_DEFAULT() ((classic_spp_config_t){0})
#define ESP_OK 0
#define GPIO_NUM_0 0
typedef unsigned TickType_t;
static int64_t t=500;
static int step,mounts,full,early_seen,neutral,stopped;
static bool idle_run, rearmed, turbo, switching, options, r2, scripted;
static int taps;
static bool down;
// One report per row, in DS3 button bytes, and the controls USB must send.
// Rows before SKIP use slot 0, then PS+Right loads slot 1.
enum { FULL, EARLY, GAP, SKIP=0xffff };
static const struct { uint8_t a,b,ps,l2,kind; uint16_t buttons; uint8_t out_l2,latched,shift,buzz; } script[]={
    {0},
    {.b=64,.kind=EARLY,.buttons=1,.latched=1},
    {.b=64,.buttons=1,.latched=1},                  // same press, one toggle
    {.buttons=1,.latched=1},
    {.b=32|4,.buttons=1|8,.latched=1,.shift=1},     // L1 layer: circle to triangle
    {.b=32,.buttons=1|2,.latched=1},
    {.b=64,.kind=EARLY},
    {.b=64},
    {.b=1,.l2=150,.buttons=64,.out_l2=255},
    {.b=1,.l2=95,.kind=EARLY},                      // reset above the hair point
    {.b=1,.l2=145},
    {.b=1,.l2=240,.buttons=64|4,.out_l2=255},       // pressed again, plus stage 2
    {0},
    {.ps=1},
    {.b=8,.ps=1,.buzz=1},                           // pause Turbo
    {.ps=1,.buzz=1},
    {.b=64,.buttons=1,.latched=1,.buzz=1},
    {.a=32,.b=64,.ps=1,.kind=EARLY,.buttons=1,.latched=1,.buzz=1},
    {.a=32,.b=64,.ps=1,.buttons=SKIP},                    // reload before the next USB update
    {.a=32,.b=64,.ps=1,.buzz=1},                    // latch gone, held Cross and gesture swallowed
    {.buzz=1},                                      // no PS tap after the gesture
    {.ps=1,.buzz=1},
    {.buttons=PS_MASK,.buzz=1},
    {.b=64,.buttons=1,.latched=1,.buzz=1},
    {.b=64,.kind=GAP},                              // lost link clears everything
    {.b=64},                                        // still held: no new latch
    {0},
    {.b=64,.buttons=1,.latched=1},
    {0},                                            // BOOT: neutral despite the latch
};
enum { ROWS=sizeof(script)/sizeof(*script) };
static uint32_t slot_version;
static int cycles;
static uint16_t shown;
static bool shown_layer;
// Measured 22.5 ms DS3 cadence. Check an input on the exact deadline,
// then another half hour idle, crossing the 32-bit microsecond wrap.
enum { PERIOD=22500, HALF_HOUR=1800000000/PERIOD };
static int classic_spp_start(classic_spp_config_t *c){return 0;}
static bool classic_spp_is_connected(void){return true;}
static void classic_spp_get_stats(classic_spp_stats_t *s){}
static void classic_spp_stop(void){stopped++;}
static int gpio_get_level(int pin){return scripted ? step!=ROWS : options ? step!=31 : switching ? step!=16 : turbo ? step!=401 : idle_run || step!=9;}
static int command(bool l){return 0;}
static int phy_get_tsens_value(void){return 40;}
static int temperature_sensor_ll_load_calib_param(void){return 0;}
static int64_t esp_timer_get_time(void){return t;}
static void restart(bool pause){assert(pause!=idle_run);rearmed=!pause;}
static unsigned xTaskGetTickCount(void){return t/1000;}
static void vTaskDelay(int ticks){t+=ticks*1000;}
#define pdMS_TO_TICKS(n) (n)
uint32_t settings_version(void){return slot_version;}
bool settings_multiple(void){return scripted;}
bool settings_cycle(int direction){assert(scripted && direction==1);cycles++;slot_version++;return true;}
void settings_indicators(uint16_t latched,bool shifted){shown=latched;shown_layer=shifted;}
profile_t settings_current(void){
    profile_t p=DEFAULT_PROFILE;
    if(turbo || switching){p.turbo=10; p.map[5]=7;} // physical R1 -> analog R2
    if(options) {
        p.turbo=9; p.map[5]=7;
        p.options=1|(1<<AIM_SHIFT)|(2<<RIGHT_SHIFT);
    }
    if (r2) { p.turbo|=TURBO_R2; p.map[5]=5; }
    return p;
}
preset_t settings_preset(void){
    preset_t p={settings_current(),DEFAULT_EXTRA};
    if(scripted) {
        p.extra.toggles[0]=1;
        p.extra.notify=1;
        if(!slot_version) {
            p.base.turbo=8; p.base.hair[0]=20;
            p.extra.shift=4; p.extra.layer[1]=3;
            p.extra.reset[0]=20; p.extra.stage[0]=90; p.extra.action[0]=2;
        }
        // The center is off by 8. Neutral must stay exact without a link.
        for(int i=0;i<4;i++) p.extra.center[i]=120;
        assert(valid_profile(&p.base) && valid_extra(&p.base,&p.extra));
    }
    return p;
}
void settings_commit(void){}
static void usb_start(void){mounts++;assert(step==((idle_run||turbo||switching||options||scripted)?1:2));}
static void usb_stop(void){assert(stopped);}
static int classic_spp_read(uint8_t *r,size_t n,int wait){
    if (!wait)return 0;
    step++;
    if (scripted) {
        assert(step<=ROWS);
        int i=step-1;
        t+=script[i].kind==GAP ? 150000 : PERIOD/2;
        uint8_t sample[49]={1,[2]=script[i].a,script[i].b,script[i].ps,
                            [6]=120,120,120,120,[18]=script[i].l2,[30]=5};
        SET(LED_READY,1);
        if(script[i].kind!=FULL) { memset(r,0,49);pack_controls(r,sample,t); }
        else memcpy(r,sample,49);
        return 49;
    }
    if (options) {
        t+=PERIOD/2;
        uint8_t sample[49]={1,[6]=128,128,170+(step%3),128,[30]=5};
        if(step==1) { sample[8]=170; SET(LED_READY,1); SET(MOTOR_VALUE,0x8001); SET(MOTOR_WRITES,1); }
        if(r2) {
            sample[3]|=8; // hold R1 independently throughout the burst
            if(step==5) {sample[3]=10;sample[19]=77;}
        }
        if(step==2 || step==3) { sample[4]=1; sample[2]=16; }
        if(step==4) sample[2]=16;
        if(step==5 && !r2) sample[3]=8;
        if(step>=6 && step<10) sample[3]|=4; // physical L1
        if(step==2) { memset(r,0,49);pack_controls(r,sample,t); }
        else memcpy(r,sample,49);
        return 49;
    }
    if (switching) {
        assert(step<=16);
        t+=PERIOD/2;
        uint8_t sample[49]={1,[3]=64,[6]=128,128,128,128,[30]=5};
        if ((step>=2 && step<=5) || (step>=10 && step<=13)) sample[4]=1;
        if ((step>=3 && step<=6) || step==8 || step==11 || step==12 || step==15) sample[3]|=8;
        if(r2 && (sample[3]&8)) {sample[3]=66;sample[19]=120;}
        SET(LED_READY,1);
        if(step==3 || step==11) { memset(r,0,49);pack_controls(r,sample,t); }
        else memcpy(r,sample,49);
        return 49;
    }
    if (turbo) {
        assert(step<=401);
        t+=1000;
        // Send complete samples about every 22 ms, a physical release at
        // 215 ms, then a short second hold followed by silence.
        if (step!=216 && step!=236 && (step>199 || (step-1)%22)) return 0;
        uint8_t sample[49]={1,[3]=step==216?64:72,[6]=128,128,128,128,[30]=5};
        SET(LED_READY,1);
        memcpy(r,sample,sizeof(sample));
        return sizeof(sample);
    }
    if (idle_run) {
        assert(step<=1+2*HALF_HOUR);
        t+=PERIOD;
        // Recorded resting sticks and a fixed tilted pose with sensor noise.
        uint8_t sample[49]={1,[6]=126,131+(step&1),127,123,[30]=5,
                            [41]=2,107+(step&1),1,131,1,140,1,121};
        if (step==1+HALF_HOUR) sample[3]=64; // Cross resets the deadline
        SET(LED_READY,1);
        memcpy(r,sample,sizeof(sample));
        return sizeof(sample);
    }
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
void settings_sample(bool live,uint8_t bat,bool cal,pad_t raw,pad_t out,int16_t yaw,uint32_t count,bool turbo_active,uint8_t hz){
    if(scripted) {
        assert(raw.x==(live?120:128)); // Studio needs uncalibrated input
        return;
    }
    if(options){
        assert(live && turbo_active && hz==(step<3?9:10));
        assert(out.hat==8 && out.rx==170 && !(out.buttons&PS_MASK));
        return;
    }
    if(switching){
        assert(live && turbo_active==(step<4 || step>=12));
        assert((raw.buttons&1) && out.buttons==(step==8 || step==15 ? 129:1));
        return;
    }
    if(turbo){
        assert(count==GET(MAPPED));
        if (live) assert(raw.buttons==(step>=216 && step<236?1:1|R1_MASK));
        else assert(!raw.buttons && !out.buttons);
        return;
    }
    if(idle_run){assert(live && raw.rx==127 && out.ry==123);return;}
    assert(bat==5 && count==(step<7?1:2));
    assert(live==(step!=5 && step!=6));
}
static void usb_update(pad_t p,const motion_t *m,int64_t now,const uint32_t *early){
    if(scripted){
        int i=step-1;
        assert(script[i].buttons!=SKIP);
        assert(p.buttons==script[i].buttons && p.l2==script[i].out_l2 && !p.r2 && p.hat==8);
        assert(p.x==128 && p.y==128 && p.rx==128 && p.ry==128);
        if(step<ROWS) {
            assert(shown==script[i].latched && shown_layer==script[i].shift);
            assert((GET(MOTOR_PENDING)&0xffff)==script[i].buzz);
        }
        return;
    }
    if(options){
        bool pressed=(step>=5 && step<10) || (step>=14 && step<19) || (step>=23 && step<28);
        assert(p.r2==(pressed?255:0));
        if (r2 && step<31) assert((p.buttons&R1_MASK) && !!(p.buttons&R2_MASK)==pressed);
        if(step==6)assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|(10u<<OUTPUT_RATE_SHIFT)|0x4000));
        if(step==10)assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|(10u<<OUTPUT_RATE_SHIFT)|0x8001));
        return;
    }
    if(switching){
        assert(p.buttons==(step==16?0:step==8 || step==15?129:1));
        assert(p.r2==(step==8 && r2 ? 120 : step==8 || step==15?255:0));
        uint32_t cmd=GET(MOTOR_PENDING);
        if(step==1 || step==12) assert(cmd==(OUTPUT_VALID|OUTPUT_TURBO));
        else if(step==4) assert(cmd==OUTPUT_VALID);
        else assert(!cmd);
        SET(MOTOR_PENDING,0);
        return;
    }
    if(turbo){
        // USB must change between RF samples, without dropping held Cross.
        bool pressed=(step<216 && ((step-1)/50)%2==0) || (step>=236 && step<286);
        ds4_t report=ds4_encode(p,0);
        assert(report.r2==(pressed?255:0) && report.buttons==(pressed?8:0));
        assert((report.face_hat&32)==(step<=336?32:0));
        if(pressed && !down) taps++;
        down=pressed;
        return;
    }
    if(idle_run){
        if(step==1+2*HALF_HOUR) {assert(!memcmp(&p,&NEUTRAL,sizeof(p)));neutral++;}
        else assert(p.ry==123 && p.buttons==(step==1+HALF_HOUR));
        return;
    }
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
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    options=true;
    session(true,true,true);
    assert(stopped==1 && GET(MAPPED)==29);
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    r2=true;
    session(true,true,true);
    assert(stopped==1 && GET(MAPPED)==29);
    r2=false;
    options=false;
    turbo_switch_t preview={.hz=8,.show_until=t+RATE_VIEW_US};
    SET(MOTOR_VALUE,0);
    feedback(t,true,&DEFAULT_PROFILE,NEUTRAL,&preview,false);
    assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|(8u<<OUTPUT_RATE_SHIFT)));
    feedback(t+RATE_VIEW_US,true,&DEFAULT_PROFILE,NEUTRAL,&preview,false);
    assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|OUTPUT_TURBO));
    feedback(t+RATE_VIEW_US,false,&DEFAULT_PROFILE,NEUTRAL,&preview,false);
    puts("PASS early PS+Up suppression, live rate, 3 taps on remapped trigger, adaptive motors and stick stabilization");
    // A pulse joins a game effect and hands the motors back unchanged.
    SET(MOTOR_VALUE,0x8000); COUNT(MOTOR_WRITES);
    turbo_switch_t off={0};
    feedback(t,true,&DEFAULT_PROFILE,NEUTRAL,&off,true);
    assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|0x8001));
    feedback(t,true,&DEFAULT_PROFILE,NEUTRAL,&off,false);
    assert(GET(MOTOR_PENDING)==(OUTPUT_VALID|0x8000));
    SET(MOTOR_VALUE,0);
    feedback(t,true,&DEFAULT_PROFILE,NEUTRAL,&off,true);
    feedback(t,false,&DEFAULT_PROFILE,NEUTRAL,&off,true);
    assert(GET(MOTOR_PENDING)==OUTPUT_VALID); // never without a link
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    scripted=true;
    session(true,true,true);
    assert(stopped==1 && mounts==1 && cycles==1);
    scripted=false;
    slot_version=0;
    puts("PASS early and full toggles, layer, reset, stage 2, slot switch, notify pulses, link loss and calibrated neutral");
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    switching=true;
    session(true,true,true);
    assert(stopped==1 && GET(MAPPED)==13);
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    r2=true;
    session(true,true,true);
    assert(stopped==1 && GET(MAPPED)==13);
    r2=false;
    switching=false;
    puts("PASS physical R2 burst with held R1, early PS+R2, pause with analog pressure and resume");
    puts("PASS complete and early PS+R1 suppression, remapped R2, held Cross, LED changes only on toggles");
    step=mounts=stopped=0;
    memset(trace,0,sizeof(trace));
    turbo=true;
    session(true,true,true);
    assert(taps==4 && !down && GET(MAPPED)==12 && stopped==1);
    turbo=false;
    puts("PASS session R1 Turbo to DS4 trigger, held Cross, physical release, stale link and BOOT");
    pad_t p=NEUTRAL;
    assert(!pad_active(p));
    p.rx=138;assert(!pad_active(p));
    p.ry=129;assert(pad_active(p));
    p=NEUTRAL;p.x=117;assert(pad_active(p));
    p=NEUTRAL;p.l2=1;assert(pad_active(p));
    p=NEUTRAL;p.r2=1;assert(pad_active(p));
    p=NEUTRAL;p.hat=0;assert(pad_active(p));
    idle_t idle={0};
    motion_t m={0};
    idle_report(&idle,1,p,&m);
    idle_report(&idle,2,p,&m);
    assert(idle.last_input==2); // held D-pad
    m.accel[1]=1023;idle_report(&idle,3,NEUTRAL,&m);assert(idle.last_input==2);
    m.accel[1]++;idle_report(&idle,4,NEUTRAL,&m);assert(idle.last_input==4);
    idle_report(&idle,5,NEUTRAL,&m);assert(idle.last_input==4);
    m.yaw=-160;idle_report(&idle,6,NEUTRAL,&m);assert(idle.last_input==6);
    step=mounts=stopped=neutral=0;
    t=INT64_C(3000000000);
    memset(trace,0,sizeof(trace));
    idle_run=true;
    session(true,true,true);
    assert(rearmed && step==1+2*HALF_HOUR && mounts==1 && stopped==1 && neutral==1);
    puts("PASS drift, held controls, tilt, yaw, deadline Cross, 30 min idle, neutral, stop and re-arm");
}
EOF
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink -Itests "$d/session.c" -o "$d/session"
"$d/session"
