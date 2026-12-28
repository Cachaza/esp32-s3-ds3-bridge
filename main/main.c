// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include "classic_spp.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "driver/gpio.h"
#include "hal/temperature_sensor_ll.h"
#include "pad.h"
#include "controls.h"
#include "motion.h"
#include "idle.h"
#include "trace.h"
#include "timing.h"
#include "settings.h"
#include "actions.h"

extern int16_t phy_get_tsens_value(void);
void probe(void);
void usb_start(void);
void usb_stop(void);
void usb_update(pad_t,const motion_t *,int64_t,const uint32_t *);
uint32_t trace[TRACE_COUNT];
// The radio also timestamps input in serial-only builds without USB.
uint32_t input_us[TIMING_SLOTS];
radio_time_t pending_radio, input_radio[TIMING_SLOTS];

// Software stop returns to the console. Reset or power cycling always arms
// the receiver. A watchdog/panic must not loop through RF initialization.
static RTC_NOINIT_ATTR uint32_t pause_on_restart;
// Estimated pulse: long enough to feel, and over four 22.5 ms DS3 reports.
// One refresh interval, so a pulse needs no more than one refresh.
enum { MAINTENANCE=0x4453334d, LINK_LOSS_US=2500000, NEUTRAL_US=100000, NOTIFY_US=NEUTRAL_US };
static uint8_t addr[6];

static int command(bool listening) {
    int c=getchar();
    if (c==EOF) clearerr(stdin);
#ifdef STUDIO_BINDING
    if (c=='I') printf("DS3 studio=1 binding=%08lx host=%02x:%02x:%02x:%02x:%02x:%02x\n",
                       (unsigned long)studio_binding.crc,addr[0],addr[1],addr[2],addr[3],addr[4],addr[5]);
#endif
    if (c=='?') printf("DS3 %02x:%02x:%02x:%02x:%02x:%02x\n",addr[0],addr[1],addr[2],addr[3],addr[4],addr[5]);
    if (c=='S') printf("DS3 mode=%s reset=%d scans=%lu temp10=%ld\n",
                       listening ? "listening" : "maintenance",esp_reset_reason(),
                       (unsigned long)GET(SCANS),(long)GET(TEMP10));
    return c;
}

static void restart(bool pause) {
    while (!gpio_get_level(GPIO_NUM_0)) vTaskDelay(1);
    pause_on_restart=pause ? MAINTENANCE : 0;
    esp_restart();
}

// Coalesce USB effects at the measured DS3 report cadence. Refresh finite
// motor commands until stopped, at most one supervision interval without
// host updates. A fresh zero command takes priority over refresh.
static void feedback(int64_t now,bool live,const profile_t *profile,pad_t raw,const turbo_switch_t *sw,bool pulse) {
    static uint32_t seen, sent;
    static int64_t updated, refresh;
    uint32_t version=GET(MOTOR_WRITES);
    if (version!=seen) { seen=version; updated=now; }
    uint32_t desired=live && now-updated<LINK_LOSS_US ? tune_motors(GET(MOTOR_VALUE),profile,raw) : 0;
    if (live && pulse) desired|=1; // small motor, on top of any game effect
    bool refresh_motors=desired && now>=refresh;
    // The LEDs and rumble share a report. A steady LED needs no refresh.
    if (live && sw->hz && GET(LED_READY)) {
        if (now<sw->show_until) desired|=(uint32_t)sw->hz<<OUTPUT_RATE_SHIFT;
        else if (!sw->paused) desired|=OUTPUT_TURBO;
    }
    if (desired!=sent || refresh_motors) {
        SET(MOTOR_PENDING,OUTPUT_VALID | desired);
        sent=desired;
        refresh=now+NEUTRAL_US;
    }
}

static pad_t shortcut_source(const turbo_switch_t *s,pad_t pad) {
    return shortcut_active(s) ? turbo_source(s,pad) : pad;
}

static void session(bool usb,bool rf,bool automatic) {
    if (rf) {
        classic_spp_config_t c=CLASSIC_SPP_CONFIG_DEFAULT();
        c.device_name="S3 DS3";
        c.class_of_device=0x0104;
        c.discoverable=false;
        c.tx_power=0;
        c.rx_buffer_size=1024;
        c.tx_buffer_size=256;
        if (classic_spp_start(&c)!=ESP_OK) restart(true);
    }
    bool mounted=false;
    int64_t start=esp_timer_get_time(), next=start, fresh=0;
    pad_t pad=NEUTRAL, out=NEUTRAL;
    uint8_t battery=0xff;
    uint32_t pver=settings_version();
    preset_t preset=settings_preset();
    profile_t profile=preset.base;
    extra_t extra=preset.extra;
    actions_t actions=ACTIONS_RESET;
    uint16_t shown_latched=0;
    bool shown_shift=false, switched=false;
    int64_t notify_until=0;
    motion_t motion={0};
    gyro_t gyro={0};
    idle_t idle={0};
    fire_t fire={0};
    bool firing=false;
    pad_t anchor=NEUTRAL;
    turbo_switch_t shortcut={.hz=turbo_hz(&profile),.r2=(profile.turbo&TURBO_R2)!=0};
    bool released=false, pause=true, prev_live=false, dirty_out=true;
    uint32_t controls_at=0;
    bool early=false;
    int64_t first=0;
    int64_t last_down=start;
    for (;;) {
        uint8_t r[DS3_BYTES];
        int got=0;
        TickType_t tick=0;
        if (rf) {
            // Wake immediately when a controls or complete entry arrives from
            // the radio core, bounded to one tick for USB retries,
            // button handling and link supervision at the original 1 kHz.
            tick=xTaskGetTickCount();
            got=classic_spp_read(r,sizeof(r),1);
        }
        int64_t now=esp_timer_get_time();
#ifdef DS3_ROLE_LAB
        // Guest-only bench spans two 2 s phases and one final stats tick.
        if (GET(GUEST_MODE)==2 && now-start>=4250000) break;
#endif
        if (!automatic && now-start >= (rf?30000000:10000000)) break;
        if (!gpio_get_level(GPIO_NUM_0)) {
            if (released) break;
            last_down=now;
        } else if (now-last_down>=50000) released=true;
        if (automatic && !mounted && command(true)=='M') break;
        bool live=false;
        uint32_t ver=settings_version();
        if (ver!=pver) {
            pver=ver;
            preset=settings_preset();
            profile=preset.base;
            extra=preset.extra;
            notify_until=switched && extra.notify ? now+NOTIFY_US : 0;
            switched=false;
            shortcut.paused=false;
            shortcut.hz=turbo_hz(&profile);
            shortcut.r2=(profile.turbo&TURBO_R2)!=0;
            shortcut.show_until=0;
            fire=(fire_t){.held=trigger_held(&shortcut,&profile,pad)};
            anchor=NEUTRAL;
            // Finish swallowing a shortcut even if Studio disables Turbo
            // while PS or the triggering button is still down.
            if (!shortcut_active(&shortcut)) shortcut=(turbo_switch_t){0};
            // Release latches. Evaluate held triggers with the new settings.
            actions=ACTIONS_RESET;
            actions_report(&actions,&profile,&extra,shortcut_source(&shortcut,pad));
            shown_latched=0;
            shown_shift=false;
            settings_indicators(0,false);
            dirty_out=true;
        }
        if (rf) {
            if (got==sizeof(r)) {
                shortcut.slots=settings_multiple();
                do {
                    if (r[0]==CONTROL_TAG) {
                        // Only an established live session can use controls
                        // early. Keep the last complete motion and battery.
                        if (!GET(COMPLETE_ONLY) && mounted && prev_live && now-fresh<=NEUTRAL_US) {
                            controls_at=unpack_controls(r);
                            if (map_ds3(&pad,r,sizeof(r))) {
                                early=dirty_out=true;
                                actions_report(&actions,&profile,&extra,shortcut_source(&shortcut,pad));
                                if (pad_active(calibrate(pad,&extra))) idle.last_input=now;
                            }
                        }
                        continue;
                    }
                    if (!map_ds3(&pad,r,sizeof(r))) continue;
                    early=false;
                    if (shortcut_active(&shortcut)) {
                        uint8_t hz=shortcut.hz;
                        bool paused=shortcut.paused;
                        turbo_report(&shortcut,pad,now);
                        if (extra.notify && (hz!=shortcut.hz || paused!=shortcut.paused))
                            notify_until=now+NOTIFY_US;
                    } else shortcut=(turbo_switch_t){0};
                    actions_report(&actions,&profile,&extra,shortcut_source(&shortcut,pad));
                    if (!first) first=now;
                    fresh=now;
                    battery=r[30];
                    motion=motion_decode(&gyro,r);
                    idle_report(&idle,now,calibrate(pad,&extra),&motion);
                    for (int i=0;i<4;i++) SET(MOTION_X+i,motion.raw[i]);
                    COUNT(MAPPED);
#ifdef DS3_ROLE_LAB
                    // Read the same FIFO-indexed timestamps as USB. Keep all
                    // formatting on the consumer core, outside the radio loop.
                    unsigned id=GET(MAPPED), slot=id%TIMING_SLOTS;
                    uint32_t delivered=__atomic_load_n(&input_us[slot],__ATOMIC_ACQUIRE);
                    radio_time_t rt=input_radio[slot];
                    printf("INPUT %u %u %u %lu %lu %lu %u %u %u\n",
                           (unsigned)GET(PEERS),(unsigned)GET(ROLE_STATE),id,
                           (unsigned long)rt.first_us,(unsigned long)rt.accepted_us,
                           (unsigned long)delivered,rt.fragments,rt.first_type,(unsigned)GET(ROLE_STRIDE));
#endif
                    dirty_out=true;
                    if (shortcut.cycle && settings_cycle(shortcut.cycle)) switched=true;
                } while (!switched && classic_spp_read(r,sizeof(r),0)==sizeof(r));
            }
            // Load the new profile before sending or reading anything else.
            if (switched && settings_version()!=pver) continue;
            bool connected=classic_spp_is_connected();
            live=connected && fresh && now-fresh<=NEUTRAL_US;
            if (!live) { early=false; pad=NEUTRAL; motion=(motion_t){0}; }
            if (live!=prev_live) { prev_live=live; dirty_out=true; }
            if (!live) {
                // A missing report is not a physical PS release. Require a
                // new PS press after a gap, retaining the session choice.
                shortcut.armed=shortcut.ps=shortcut.ps_tap=false;
                shortcut.show_until=0;
                fire=(fire_t){.held=fire.held};
                anchor=NEUTRAL;
                actions=ACTIONS_RESET;
                notify_until=0;
            }
            if (actions.latched!=shown_latched || actions.shifted!=shown_shift) {
                shown_latched=actions.latched;
                shown_shift=actions.shifted;
                settings_indicators(shown_latched,shown_shift);
            }
            feedback(now,live,&profile,with_toggles(&actions,&extra,pad),&shortcut,now<notify_until);
            if (now>=next) {
                int temp10=10*phy_get_tsens_value()-temperature_sensor_ll_load_calib_param();
                SET(TEMP10,temp10);
                if (temp10>=600) break;
                classic_spp_stats_t s={0};
                classic_spp_get_stats(&s);
                SET(RX,s.rx_packets); SET(TX,s.tx_packets); SET(CRC,s.crc_errors); SET(LATE,s.late_slots);
                if (!usb) {
#ifdef DS3_ROLE_LAB
                    printf("ROLE peer=%u state=%u features=%x instant=%u reject=%x fhs=%u id=%u poll=%u ack=%u late=%u full=%u timeout=%u central_inputs=%u"
                           " misses=%u max_misses=%u idle_skips=%u searches=%u relocks=%u skew_samples=%d relock_samples=%d\n",
                           (unsigned)GET(PEERS),(unsigned)GET(ROLE_STATE),(unsigned)GET(ROLE_FEATURES),
                           (unsigned)GET(ROLE_INSTANT),(unsigned)GET(ROLE_REJECT),(unsigned)GET(ROLE_FHS),
                           (unsigned)GET(ROLE_ID),(unsigned)GET(ROLE_POLLS),(unsigned)GET(ROLE_ACK),
                           (unsigned)GET(ROLE_LATE),(unsigned)GET(ROLE_FULL),(unsigned)GET(ROLE_TIMEOUT),
                           (unsigned)GET(ROLE_INPUTS),(unsigned)GET(ROLE_MISSES),(unsigned)GET(ROLE_MAX_MISSES),
                           (unsigned)GET(ROLE_IDLE_SKIPS),(unsigned)GET(ROLE_SEARCHES),(unsigned)GET(ROLE_RELOCKS),
                           (int)GET(ROLE_SKEW),(int)GET(ROLE_RELOCK_SHIFT));
                    printf("RATE auto=%u preferred=%u dm1=%u dh1=%u weak=%u saved=%u\n",
                           (unsigned)GET(ROLE_AUTO_RATE),(unsigned)GET(ROLE_PREF),
                           (unsigned)GET(ROLE_DM1),(unsigned)GET(ROLE_DH1),
                           (unsigned)GET(ROLE_WEAK),(unsigned)GET(GUEST_SAVED));
                    if (GET(GUEST_MODE))
                        printf("GUEST beacons=%u polls=%u late=%u rx=%u crc=%u reports=%u invalid=%u dup=%u\n",
                            (unsigned)GET(GUEST_BEACONS),(unsigned)GET(GUEST_POLLS),(unsigned)GET(GUEST_LATE),
                            (unsigned)GET(GUEST_RX),(unsigned)GET(GUEST_CRC),(unsigned)GET(GUEST_REPORTS),
                            (unsigned)GET(GUEST_INVALID),(unsigned)GET(GUEST_DUP));
#endif
                    printf("STAT");
                    for(int i=0;i<TRACE_COUNT;i++) printf(" %lu",(unsigned long)GET(i));
                    printf("\n");
                }
                next=now+250000;
            }
            // Keep Serial/JTAG while waiting. A powered-off controller must
            // not occupy player one in a game or block the setup tool.
            if (automatic && fresh && (!connected || now-fresh>=LINK_LOSS_US)) {
                pause=false;
                break;
            }
            // Decide only on fresh complete input, after draining the queue.
            // Use the ordinary neutral, motor-stop and Bluetooth detach path,
            // then listen for PS again instead of pausing like BOOT.
            if (automatic && mounted && live && fresh==now && now-idle.last_input>=IDLE_TIMEOUT_US) {
                pause=false;
                break;
            }
            // Wait no longer than one supervision interval for the LED.
            if (automatic && first && !mounted && !GET(LED_READY) && now-first>=LINK_LOSS_US) {
                pause=false;
                break;
            }
        } else {
            uint8_t rx=((now-start)/1000000)%2 ? 160 : 128;
            if (pad.rx!=rx) { pad.rx=rx; dirty_out=true; }
        }
        if (mounted || (usb && (!rf || (live && GET(LED_READY))))) {
            // Run on the USB retry tick too. Turbo edges do not count as
            // wireless reports or physical activity.
            pad_t source=shortcut_source(&shortcut,pad);
            uint8_t rate=shortcut.paused ? 0 : shortcut.hz;
            // An early fragment can cancel a burst before its full report.
            if ((pad.buttons&PS_MASK) && fire.remaining) shortcut.used=true;
            bool pressed=live && fire_step(&fire,rate,profile.turbo&TURBO_VARY,
                                           profile.options&BURST_MASK,
                                           trigger_held(&shortcut,&profile,source),
                                           pad.buttons&PS_MASK,now,fresh);
            if (dirty_out || pressed!=firing) {
                firing=pressed;
                if (live) source=actions_source(&actions,&extra,source);
                trigger_output(&shortcut,&source,pressed);
                if (profile.options>>LEFT_SHIFT) stabilize(&source,&anchor,&profile);
                out=actions_output(&actions,&profile,&extra,source,motion.yaw);
                settings_sample(live,battery,gyro.zero!=0,pad,out,motion.yaw,GET(MAPPED),rate!=0,shortcut.hz);
                dirty_out=false;
            }
            if (!mounted) { usb_start(); mounted=true; }
            usb_update(out,&motion,now,early?&controls_at:NULL);
        }
        // Only sleep when no wait happened (USB-only mode or link down returning
        // -1 immediately). Avoid double-waiting after a blocking read.
        if (!rf || (got<0 && xTaskGetTickCount()==tick)) vTaskDelay(1);
    }
    if (mounted) {
        motion=(motion_t){0};
        usb_update(NEUTRAL,&motion,esp_timer_get_time(),NULL);
        feedback(esp_timer_get_time(),false,&profile,NEUTRAL,&shortcut,false);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (rf) classic_spp_stop();
    if (mounted) usb_stop();
#ifndef DS3_ROLE_LAB
    settings_commit();
#endif
    restart(pause);
}

void app_main(void) {
    setvbuf(stdin,NULL,_IONBF,0);
    setvbuf(stdout,NULL,_IONBF,0);
    ESP_ERROR_CHECK(classic_spp_get_address(addr));
    gpio_set_direction(GPIO_NUM_0,GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_0,GPIO_PULLUP_ONLY);
#ifdef STUDIO_BINDING
    if (!load_binding()) {
        // Fail closed, even on BOOT or diagnostic commands. Keep Serial/JTAG.
        for (;;) {
            if (getchar()=='S') printf("DS3 mode=unbound\n");
            else clearerr(stdin);
            vTaskDelay(1);
        }
    }
#endif
    settings_load();
#ifdef DS3_ROLE_LAB
    // No autostart, BOOT start, USB takeover or normal service commands.
    printf("ROLE idle, 30 s radio only: R baseline, C pacing sweep, J guest, B guest only\n");
    for (;;) {
        int c=command(false);
        if (c=='R' || c=='C' || c=='J' || c=='B') {
            SET(GUEST_MODE,c=='B'?2:c=='J');
            SET(ROLE_PACE,c=='C');
            session(false,true,false);
        }
        vTaskDelay(1);
    }
#endif
    esp_reset_reason_t reason=esp_reset_reason();
    bool automatic=reason==ESP_RST_POWERON || reason==ESP_RST_EXT || reason==ESP_RST_USB ||
                   (reason==ESP_RST_SW && pause_on_restart!=MAINTENANCE);
    pause_on_restart=0;
    if (automatic) session(true,true,true);
    for (;;) {
        int c=command(false);
        if (c=='A' || !gpio_get_level(GPIO_NUM_0)) session(true,true,true);
        if (c=='P') { pause_on_restart=MAINTENANCE; probe(); }
        if (c=='L' || c=='G' || c=='T') { printf("START %c\n",c); session(c!='L',c!='T',false); }
        vTaskDelay(1);
    }
}
