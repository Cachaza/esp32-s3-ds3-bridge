// SPDX-License-Identifier: AGPL-3.0-or-later
// USB-only experiment: does one ESP32-S3 appear as two gamepads? No radio.
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "class/hid/hid_device.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_mac.h"
#include "esp_private/usb_phy.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "descriptors.h"
#include "ds4.h"
#include "pattern.h"

_Static_assert(CFG_TUD_HID==PADS, "Set CONFIG_TINYUSB_HID_COUNT to PADS (4)");
_Static_assert(CFG_TUD_HID_EP_BUFSIZE>=1+sizeof(ds4_t), "A DS4 report with its ID needs 64 bytes");

enum {
    SESSION_MS=180000, // estimate: a dozen patterns, then serial returns unaided
    SETTLE_MS=10000,   // estimate: time to observe enumeration before any report
    RESULT_MAGIC=0x44554134
};

static const char *strings[]={(char[]){9,4},"S3 Lab","S3 Dual Pad Test","DUAL-EXP-2","Pad 1","Pad 2","Pad 3","Pad 4"};
enum { SERIAL_STRING=3 };

typedef struct {
    uint32_t sent, done, failed, out, calibration, identity, firmware;
} counts_t;
typedef struct {
    uint32_t magic, pads, mounted, patterns;
    char why[8];
    counts_t pad[PADS];
    uint32_t check;
} result_t;
// Survives the restart back to serial, but not a power cycle.
static RTC_NOINIT_ATTR result_t saved;
static counts_t counts[PADS];
static bool retry[PADS];
static ds4_t last[PADS];
// TinyUSB can request the last report while the producer updates it.
static portMUX_TYPE report_lock=portMUX_INITIALIZER_UNLOCKED;
static uint8_t identity[PADS][15];
#define ADD(field) __atomic_add_fetch(&(field),1,__ATOMIC_RELAXED)

static uint32_t checksum(const result_t *r) {
    uint32_t n=2166136261u; // FNV-1a
    for (size_t i=0;i<offsetof(result_t,check);i++) n=(n^((const uint8_t *)r)[i])*16777619u;
    return n;
}

uint8_t const *tud_hid_descriptor_report_cb(uint8_t itf) { return desc; }

uint16_t tud_hid_get_report_cb(uint8_t itf,uint8_t id,hid_report_type_t type,uint8_t *buf,uint16_t size) {
    // Same calibration values as the receiver.
    static const int16_t calibration[18]={
        0,0,0, 1440,-1440,1440,-1440,1440,-1440, 90,90,
        8192,-8192,8192,-8192,8192,-8192,0
    };
    static const uint8_t firmware[48]="S3 Dual Pad Test";
    if (itf>=PADS) return 0;
    ds4_t snapshot;
    const void *data=NULL;
    uint16_t n=0;
    if (type==HID_REPORT_TYPE_FEATURE) {
        if (id==0x02) { data=calibration; n=sizeof(calibration); ADD(counts[itf].calibration); }
        if (id==0x12) { data=identity[itf]; n=sizeof(identity[itf]); ADD(counts[itf].identity); }
        if (id==0xa3) { data=firmware; n=sizeof(firmware); ADD(counts[itf].firmware); }
    }
    if (type==HID_REPORT_TYPE_INPUT && id==1) {
        portENTER_CRITICAL(&report_lock);
        snapshot=last[itf];
        portEXIT_CRITICAL(&report_lock);
        data=&snapshot;
        n=sizeof(snapshot);
    }
    if (!data) return 0; // vendor reports 0xd0-0xdc are declared, not served
    if (n>size) n=size;
    memcpy(buf,data,n);
    return n;
}

void tud_hid_set_report_cb(uint8_t itf,uint8_t id,hid_report_type_t type,const uint8_t *buf,uint16_t n) {
    if (itf<PADS && type==HID_REPORT_TYPE_OUTPUT) ADD(counts[itf].out);
}
void tud_hid_report_complete_cb(uint8_t itf,const uint8_t *report,uint16_t n) {
    if (itf<PADS) ADD(counts[itf].done);
}
void tud_hid_report_failed_cb(uint8_t itf,hid_report_type_t type,const uint8_t *report,uint16_t n) {
    if (itf>=PADS || type!=HID_REPORT_TYPE_INPUT) return;
    ADD(counts[itf].failed);
    __atomic_store_n(&retry[itf],true,__ATOMIC_RELEASE);
}

static uint32_t now_ms(void) { return esp_timer_get_time()/1000; }
static bool boot_down(void) { return !gpio_get_level(GPIO_NUM_0); }

// A CPU reset keeps the RTC USB mux. Give the internal PHY back explicitly.
static void serial_phy(void) {
    usb_phy_handle_t phy;
    usb_phy_config_t c={.controller=USB_PHY_CTRL_SERIAL_JTAG,.target=USB_PHY_TARGET_INT};
    ESP_ERROR_CHECK(usb_new_phy(&c,&phy));
}

static void usb_start(int pads) {
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac,ESP_MAC_BT));
    mac[0]|=2; // locally administered: never the receiver's own address
    for (int p=0;p<PADS;p++) {
        // Hosts may use this address to recognize one pad seen twice.
        for (int i=0;i<6;i++) identity[p][i]=mac[5-i];
        identity[p][0]+=p;
        last[p]=ds4_encode(NEUTRAL,0);
    }
    strings[SERIAL_STRING]=pads==1 ? "DUAL-EXP-1" : pads==4 ? "DUAL-EXP-4" : "DUAL-EXP-2";
    tinyusb_config_t c=TINYUSB_DEFAULT_CONFIG();
    c.task.xCoreID=0;
    c.descriptor.device=&device;
    c.descriptor.full_speed_config=pads==1 ? conf_one : pads==4 ? conf_four : conf_two;
    c.descriptor.string=strings;
    c.descriptor.string_count=sizeof(strings)/sizeof(*strings);
    ESP_ERROR_CHECK(tinyusb_driver_install(&c));
}

static void session(int pads,bool automatic) {
    result_t result={.magic=RESULT_MAGIC,.pads=pads,.why="timeout"};
    uint8_t sequence[PADS]={0};
    bool due[PADS]={0}, running=false;
    button_t button={0};
    const bool once=automatic;
    usb_start(pads);
    uint32_t start=now_ms(), began=0, next=0, mounted_at=0;
    for (;;) {
        vTaskDelay(1);
        uint32_t now=now_ms();
        if (now-start>=SESSION_MS) break;
        if (tud_mounted() && !result.mounted) { result.mounted=1; mounted_at=now; }
        press_t press=button_step(&button,boot_down(),now);
        if (press==HOLD) { strcpy(result.why,"boot"); break; }
        bool toggle=press==TAP;
        if (automatic && result.mounted && now-mounted_at>=SETTLE_MS) {
            automatic=false;
            if (!running) toggle=true;
        }
        bool stop=running && (toggle || now-began>=PATTERN_MS);
        // The final second of the pattern is already neutral. On a
        // timed run also send the explicit release below and return to serial.
        if (stop && once) { strcpy(result.why,"done"); break; }
        if (stop) {
            running=false;
            for (int p=0;p<pads;p++) due[p]=true; // one release for each pad
        } else if (toggle && result.mounted) {
            running=true;
            began=next=now;
            result.patterns++;
        }
        if (running && (int32_t)(now-next)>=0) {
            next=now+REPORT_MS;
            for (int p=0;p<pads;p++) due[p]=true;
        }
        for (int p=0;p<pads;p++) {
            if (__atomic_exchange_n(&retry[p],false,__ATOMIC_ACQ_REL)) due[p]=true;
            if (!due[p] || !tud_hid_n_ready(p)) continue;
            ds4_t report=ds4_encode(running ? pattern_pad(p,pads,now-began) : NEUTRAL,sequence[p]);
            if (!tud_hid_n_report(p,1,&report,sizeof(report))) continue;
            portENTER_CRITICAL(&report_lock);
            last[p]=report;
            portEXIT_CRITICAL(&report_lock);
            sequence[p]++;
            due[p]=false;
            ADD(counts[p].sent);
        }
    }
    // Release anything held. Stay silent if nothing was ever triggered.
    if (running) for (int p=0;p<pads;p++) {
        for (int i=0;i<20 && !tud_hid_n_ready(p);i++) vTaskDelay(1);
        ds4_t report=ds4_encode(NEUTRAL,sequence[p]);
        if (tud_hid_n_report(p,1,&report,sizeof(report))) ADD(counts[p].sent);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    for (int p=0;p<pads;p++) {
        // Snapshot counters with the same atomic access as USB callbacks.
#define READ(field) result.pad[p].field=__atomic_load_n(&counts[p].field,__ATOMIC_RELAXED)
        READ(sent); READ(done); READ(failed); READ(out);
        READ(calibration); READ(identity); READ(firmware);
#undef READ
    }
    result.check=checksum(&result);
    saved=result;
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_ERROR_CHECK(tinyusb_driver_uninstall());
    serial_phy();
    while (boot_down()) vTaskDelay(1);
    esp_restart();
}

static void status(void) {
    printf("DUAL mode=serial reset=%d",esp_reset_reason());
    if (saved.magic!=RESULT_MAGIC || saved.check!=checksum(&saved)) {
        printf(" last=none\n");
        return;
    }
    printf(" last=%s pads=%lu mounted=%lu patterns=%lu",saved.why,(unsigned long)saved.pads,
           (unsigned long)saved.mounted,(unsigned long)saved.patterns);
    for (int p=0;p<PADS;p++) {
        const counts_t *c=&saved.pad[p];
        printf(" pad%d=sent:%lu,done:%lu,failed:%lu,out:%lu,f02:%lu,f12:%lu,fa3:%lu",p+1,
               (unsigned long)c->sent,(unsigned long)c->done,(unsigned long)c->failed,(unsigned long)c->out,
               (unsigned long)c->calibration,(unsigned long)c->identity,(unsigned long)c->firmware);
    }
    printf("\n");
}

#ifdef DS3_PAD_BENCH
bool run_loopback(void);
#endif
void app_main(void) {
    esp_reset_reason_t reason=esp_reset_reason();
    if (reason==ESP_RST_PANIC || reason==ESP_RST_INT_WDT || reason==ESP_RST_TASK_WDT || reason==ESP_RST_WDT) {
        // The crash may have left the PHY on USB OTG, hiding the console.
        serial_phy();
        esp_restart();
    }
    setvbuf(stdin,NULL,_IONBF,0);
    setvbuf(stdout,NULL,_IONBF,0);
    gpio_set_direction(GPIO_NUM_0,GPIO_MODE_INPUT);
    gpio_set_pull_mode(GPIO_NUM_0,GPIO_PULLUP_ONLY);
    // Every boot waits here. Only a serial command attaches the gamepads.
    for (;;) {
        int c=getchar();
        if (c==EOF) clearerr(stdin);
        if (c=='S') status();
#ifdef DS3_PAD_BENCH
        if (c=='B') printf("BENCH %s\n",run_loopback() ? "PASS" : "FAIL");
#endif
        if (c=='1' || c=='2' || c=='R' || c=='F') {
            int pads=c=='1' ? 1 : c=='F' ? 4 : 2;
            bool timed=c=='R' || c=='F';
            printf("DUAL starting pads=%d trigger=%s\n",pads,timed ? "timer" : "boot");
            vTaskDelay(pdMS_TO_TICKS(100)); // let the reply leave the FIFO
            session(pads,timed);
        }
        vTaskDelay(1);
    }
}
