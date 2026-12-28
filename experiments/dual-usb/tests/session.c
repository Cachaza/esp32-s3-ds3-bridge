// SPDX-License-Identifier: AGPL-3.0-or-later
// Runs the real main.c against a simulated clock, BOOT button and TinyUSB.
// run.sh removes its #include lines, and the declarations below replace them.
#include <assert.h>
#include <setjmp.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "descriptors.h"
#include "ds4.h"
#include "pattern.h"

#define RTC_NOINIT_ATTR
#define ESP_ERROR_CHECK(x) assert(!(x))
#define pdMS_TO_TICKS(x) (x)
typedef enum { ESP_RST_POWERON=1, ESP_RST_SW=3, ESP_RST_PANIC=4, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT } esp_reset_reason_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) assert(!(*(m))++)
#define portEXIT_CRITICAL(m) assert((*(m))--==1)
enum { GPIO_NUM_0, GPIO_MODE_INPUT, GPIO_PULLUP_ONLY, ESP_MAC_BT };
#define gpio_set_direction(a,b) ((void)0)
#define gpio_set_pull_mode(a,b) ((void)0)
typedef struct { int controller, target; } usb_phy_config_t;
typedef void *usb_phy_handle_t;
enum { USB_PHY_CTRL_SERIAL_JTAG=7, USB_PHY_TARGET_INT=8 };
typedef struct {
    struct { int xCoreID; } task;
    struct { const tusb_desc_device_t *device; const uint8_t *full_speed_config; const char **string; int string_count; } descriptor;
} tinyusb_config_t;
#define TINYUSB_DEFAULT_CONFIG() ((tinyusb_config_t){0})

static uint32_t clock_ms, down_from, down_to, tap_from, tap_to;
static const char *input;
static bool host, installed, serial;
static int fail_next, pending[PADS], sent_count[PADS];
static uint8_t wire[PADS][64];
static uint32_t first_ms;
static esp_reset_reason_t reason;
static jmp_buf reset;

static int64_t esp_timer_get_time(void) { return clock_ms*1000LL; }
static esp_reset_reason_t esp_reset_reason(void) { return reason; }
static int esp_read_mac(uint8_t *m,int type) { memcpy(m,(uint8_t[]){0x10,1,2,3,4,0xff},6); return 0; }
static int gpio_get_level(int pin) {
    return !((clock_ms>=down_from && clock_ms<down_to) || (clock_ms>=tap_from && clock_ms<tap_to));
}
static int usb_new_phy(const usb_phy_config_t *c,usb_phy_handle_t *h) {
    assert(!installed && c->controller==USB_PHY_CTRL_SERIAL_JTAG && c->target==USB_PHY_TARGET_INT);
    serial=true;
    return 0;
}
static int tinyusb_driver_install(const tinyusb_config_t *c) {
    assert(!installed && c->descriptor.device==&device);
    installed=true;
    serial=false;
    return 0;
}
static int tinyusb_driver_uninstall(void) { assert(installed); installed=false; return 0; }
bool tud_mounted(void) { return installed && host; }
bool tud_disconnect(void) { return true; }
bool tud_hid_n_ready(uint8_t p) { return tud_mounted() && !pending[p]; }
bool tud_hid_n_report(uint8_t p,uint8_t id,void const *r,uint16_t n) {
    assert(tud_hid_n_ready(p) && id==1 && n==63);
    wire[p][0]=id;
    memcpy(wire[p]+1,r,n);
    pending[p]=2;
    if (!sent_count[0] && !sent_count[1]) first_ms=clock_ms;
    sent_count[p]++;
    return true;
}
static void vTaskDelay(int ms);
static void esp_restart(void) { longjmp(reset,1); }
static int fake_getchar(void) {
    if (!*input) longjmp(reset,2);
    return *input++;
}
#define getchar fake_getchar
#define app_main firmware_main
#include "main_body.h"
#undef getchar

static void vTaskDelay(int ms) {
    while (ms--) {
        clock_ms++;
        for (int p=0;p<PADS;p++) if (pending[p] && !--pending[p]) {
            if (fail_next) { fail_next--; tud_hid_report_failed_cb(p,HID_REPORT_TYPE_INPUT,wire[p],0); }
            else tud_hid_report_complete_cb(p,wire[p],64);
        }
    }
}
static int run(esp_reset_reason_t why,const char *commands) {
    reason=why;
    input=commands;
    clock_ms=first_ms=0;
    serial=installed=false;
    memset(counts,0,sizeof(counts));
    memset(retry,0,sizeof(retry));
    memset(pending,0,sizeof(pending));
    memset(sent_count,0,sizeof(sent_count));
    int r=setjmp(reset);
    if (!r) firmware_main();
    return r;
}
static void released(void) {
    ds4_t n=ds4_encode(NEUTRAL,0);
    for (int p=0;p<PADS;p++) {
        ds4_t got;
        memcpy(&got,wire[p]+1,sizeof(got));
        got.ps_counter=0;
        assert(!sent_count[p] || !memcmp(&got,&n,sizeof(n)));
    }
}
#define EXPECT_RESULT(reason_text,n) assert(serial && !installed && saved.check==checksum(&saved) && !strcmp(saved.why,reason_text) && saved.patterns==(n))

int main(void) {
    host=true;
    assert(run(ESP_RST_POWERON,"xAP?S")==2 && !installed && !sent_count[0] && !sent_count[1]);
    puts("PASS boots to serial and ignores unrelated commands");

    assert(run(ESP_RST_POWERON,"2")==1);
    EXPECT_RESULT("timeout",0);
    assert(!sent_count[0] && !sent_count[1] && saved.mounted && clock_ms<SESSION_MS+1000);
    puts("PASS two enumerated pads send nothing without a trigger, then return to serial");

    // Tap once, with two failed transfers, then hold BOOT after the pattern.
    tap_from=5000; tap_to=5100; down_from=20000; down_to=23000; fail_next=2;
    assert(run(ESP_RST_POWERON,"2")==1);
    EXPECT_RESULT("boot",1);
    assert(first_ms>=5100 && first_ms<5110 && saved.pad[0].failed+saved.pad[1].failed==2);
    for (int p=0;p<saved.pads;p++) {
        assert(saved.pad[p].sent==sent_count[p] && saved.pad[p].done+saved.pad[p].failed==sent_count[p]);
        // 12 s at 22 ms, one release, at most two retries
        assert(sent_count[p]>=PATTERN_MS/REPORT_MS && sent_count[p]<=PATTERN_MS/REPORT_MS+4);
    }
    assert(clock_ms>=23000);
    released();
    puts("PASS BOOT tap runs one pattern, hold exits after release, failed transfers retry");

    tap_from=5000; tap_to=5100; down_from=7000; down_to=8500;
    assert(run(ESP_RST_POWERON,"2")==1);
    EXPECT_RESULT("boot",1);
    released();
    puts("PASS exit during a pattern releases both pads first");

    tap_from=tap_to=down_from=down_to=0;
    // The serial reply gets 100 ms before USB starts.
    assert(run(ESP_RST_SW,"R")==1);
    EXPECT_RESULT("done",1);
    assert(first_ms>=100+SETTLE_MS && first_ms<110+SETTLE_MS && sent_count[0] && sent_count[1]);
    released();
    assert(!sent_count[2] && !sent_count[3]);
    assert(run(ESP_RST_SW,"F")==1 && saved.pads==4);
    EXPECT_RESULT("done",1);
    for (int i=0;i<4;i++) assert(sent_count[i] && saved.pad[i].done==sent_count[i]);
    released();
    assert(run(ESP_RST_SW,"1")==1 && !sent_count[1]);
    host=false;
    assert(run(ESP_RST_POWERON,"R")==1 && !sent_count[0] && !sent_count[1] && !saved.mounted);
    host=true;
    puts("PASS timed trigger, one-pad control and missing host");

    uint8_t a[64], b[64];
    assert(tud_hid_get_report_cb(0,0x12,HID_REPORT_TYPE_FEATURE,a,64)==15);
    assert(tud_hid_get_report_cb(1,0x12,HID_REPORT_TYPE_FEATURE,b,64)==15 && memcmp(a,b,6) && a[5]==0x12);
    assert(!memcmp(a+1,b+1,5));
    assert(tud_hid_get_report_cb(1,0x02,HID_REPORT_TYPE_FEATURE,b,64)==36);
    assert(!tud_hid_get_report_cb(1,0xd4,HID_REPORT_TYPE_FEATURE,b,64) && !tud_hid_get_report_cb(PADS,0x02,HID_REPORT_TYPE_FEATURE,b,64));
    puts("PASS distinct pad addresses, required DS4 features, vendor reports refused");

    for (int r=ESP_RST_PANIC;r<=ESP_RST_WDT;r++) assert(run(r,"2")==1 && serial && !sent_count[0]);
    puts("PASS a crash hands USB back to serial and restarts");
}
