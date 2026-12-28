// SPDX-License-Identifier: AGPL-3.0-or-later
#include <string.h>
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "class/hid/hid_device.h"
#include "esp_private/usb_phy.h"
#include "ds4.h"
#include "input_cache.h"
#include "feedback.h"
#include "esp_mac.h"
#include "trace.h"
#include "settings.h"

// Private compatibility mode. These USB IDs select the built-in DS4
// driver on macOS. Leave our own identifying strings on the bridge.
static const tusb_desc_device_t device={
    .bLength=sizeof(tusb_desc_device_t), .bDescriptorType=TUSB_DESC_DEVICE,
    .bcdUSB=0x0200, .bMaxPacketSize0=64, .idVendor=0x054c, .idProduct=0x09cc,
    .bcdDevice=0x0100, .iManufacturer=1, .iProduct=2, .iSerialNumber=3,
    .bNumConfigurations=1
};
static const uint8_t desc[]={
    0x05,1, 0x09,5, 0xa1,1, 0x85,1,
    // Left and right sticks
    0x09,0x30, 0x09,0x31, 0x09,0x32, 0x09,0x35,
    0x15,0, 0x26,255,0, 0x75,8, 0x95,4, 0x81,2,
    // Four-bit hat (8 = null), 14 buttons, six-bit sequence
    0x09,0x39, 0x25,7, 0x46,0x3b,1, 0x65,0x14, 0x75,4, 0x95,1, 0x81,0x42,
    0x65,0, 0x45,0, 0x05,9, 0x19,1, 0x29,14, 0x25,1, 0x75,1, 0x95,14, 0x81,2,
    0x06,0x00,0xff, 0x09,0x20, 0x25,63, 0x75,6, 0x95,1, 0x81,2,
    // Analog triggers and the rest of the 64-byte input packet
    0x05,1, 0x09,0x33, 0x09,0x34, 0x26,255,0, 0x75,8, 0x95,2, 0x81,2,
    0x06,0x00,0xff, 0x09,0x21, 0x95,54, 0x81,2,
    0x85,5, 0x09,0x22, 0x95,31, 0x91,2,
    // Linux hid-playstation reads all three during USB probe.
    0x85,2, 0x09,0x24, 0x95,36, 0xb1,2,
    0x85,0x12, 0x09,0x25, 0x95,15, 0xb1,2,
    0x85,0xa3, 0x09,0x26, 0x95,48, 0xb1,2,
    0x85,0xd5, 0x09,6, 0x95,48, 0xb1,2,
    0x85,0xd8, 0x09,9, 0x95,16, 0xb1,2,
    0x85,0xd7, 0x09,8, 0x95,60, 0xb1,2,
    0x85,0xd6, 0x09,7, 0x95,24, 0xb1,2,
    0x85,0xda, 0x09,11, 0x95,60, 0xb1,2,
    0x85,0xdb, 0x09,12, 0x95,60, 0xb1,2,
    0x85,0xdc, 0x09,13, 0x95,60, 0xb1,2,
    0x85,0xd9, 0x09,10, 0x95,32, 0xb1,2,
    0x85,0xd3, 0x09,4, 0x95,32, 0xb1,2,
    0x85,0xd4, 0x09,5, 0x95,32, 0xb1,2,
    0x85,0xd2, 0x09,3, 0x95,40, 0xb1,2,
    // Bridge diagnostics, separate from the controller's standard features.
    0x85,0xd0, 0x09,1, 0x95,60, 0xb1,2,
    0x85,0xd1, 0x09,2, 0x95,12, 0xb1,2, 0xc0
};
static const char *strings[]={(char[]){9,4},"S3 Lab","S3 DualShock 3 Bridge","DS3-BR-01","Gamepad"};
static const uint8_t conf[]={
    TUD_CONFIG_DESCRIPTOR(1,1,0,TUD_CONFIG_DESC_LEN+TUD_HID_INOUT_DESC_LEN,0,500),
    TUD_HID_INOUT_DESCRIPTOR(0,4,HID_ITF_PROTOCOL_NONE,sizeof(desc),0x02,0x81,64,1)
};
// Measure each distinct wireless report up to its first successful USB
// transfer. Both TinyUSB callbacks run on its task. USB has one IN endpoint,
// so at most one transfer is in flight. All clocks below wrap modulo 2^32.
#include "timing.h"
#include "esp_heap_caps.h"
uint32_t input_us[TIMING_SLOTS];
radio_time_t pending_radio, input_radio[TIMING_SLOTS];
static radio_sample_t radio_flight, radio_history[3];
_Static_assert(sizeof(radio_history)==60, "D7 must contain three 20-byte samples");
typedef struct { uint32_t id, received, submitted, completed; } sample_t;
static sample_t in_flight, history[3]; // 48 bytes fit one EP0 read
_Static_assert(sizeof(history)==48, "D5 must contain three 16-byte samples");
static uint32_t completed_id, transfers;

static bool controls_flight;
static pad_t flight_pad, delivered_pad;
static uint32_t flight_first, delivered_first, delivered_delay;
static void start_sample(uint32_t id,const uint32_t *early) {
    controls_flight=controls_only(early,id,completed_id);
    if (early) flight_first=*early;
    in_flight.id=id;
    if (id && id!=completed_id) {
        in_flight.received=__atomic_load_n(&input_us[id%TIMING_SLOTS],__ATOMIC_ACQUIRE);
        radio_flight=(radio_sample_t){.id=id,.radio=input_radio[id%TIMING_SLOTS]};
        in_flight.submitted=(uint32_t)esp_timer_get_time();
    }
}

void tud_hid_report_complete_cb(uint8_t itf,const uint8_t *report,uint16_t len) {
    if (len!=64 || report[0]!=1) return;
    __atomic_add_fetch(&transfers,1,__ATOMIC_RELEASE);
    // A changed control can complete before the rest of the same
    // report arrives. Match by its first-fragment stamp, never by order.
    bool changed=memcmp(&flight_pad,&delivered_pad,sizeof(flight_pad))!=0;
    delivered_pad=flight_pad;
    if (controls_flight) {
        if (!delivered_delay || delivered_first!=flight_first) {
            delivered_first=flight_first;
            delivered_delay=(uint32_t)esp_timer_get_time()-flight_first;
        }
        return;
    }
    uint32_t id=in_flight.id;
    if (!id || id==completed_id) return;
    in_flight.completed=(uint32_t)esp_timer_get_time();
    history[id%3]=in_flight;
    if (delivered_delay && radio_flight.radio.first_us==delivered_first)
        radio_flight.controls_us=delivered_delay;
    else if (changed)
        radio_flight.controls_us=UINT32_MAX; // changed output first delivered at completion
    delivered_delay=0;
    radio_history[id%3]=radio_flight;
    completed_id=id;
}

static uint16_t timing_read(uint8_t id,uint8_t *buf,uint16_t size) {
    if (id==0xd8 && size>=16) {
        uint32_t v[]={GET(EARLY_PACKETS),GET(DEFERRED_PACKETS),GET(MAX_DISPATCH),GET(MIN_LEAD)};
        memcpy(buf,v,sizeof(v));
        return sizeof(v);
    }
    if (id==0xd7 && size>=sizeof(radio_history)) {
        memcpy(buf,radio_history,sizeof(radio_history));
        return sizeof(radio_history);
    }
    if (id==0xd5 && size>=sizeof(history)) {
        memcpy(buf,history,sizeof(history));
        return sizeof(history);
    }
    if (id==0xd6 && size>=24) {
        const uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
        uint32_t values[]={__atomic_load_n(&transfers,__ATOMIC_ACQUIRE),GET(MAPPED),GET(LATE),
            heap_caps_get_free_size(caps),heap_caps_get_minimum_free_size(caps),
            heap_caps_get_largest_free_block(caps)};
        memcpy(buf,values,sizeof(values));
        return sizeof(values);
    }
    return 0;
}

static ds4_t last;
static uint8_t identity[15];
static const uint8_t firmware[48]="S3 DS3 Bridge";
// Identity scale for the already normalized gyro (16 counts per deg/s)
// and accelerometer (8192 counts/g). Signed positive/negative references.
static const int16_t calibration[18]={
    0,0,0, 1440,-1440,1440,-1440,1440,-1440, 90,90,
    8192,-8192,8192,-8192,8192,-8192,0
};
uint8_t const *tud_hid_descriptor_report_cb(uint8_t itf){return desc;}
uint16_t tud_hid_get_report_cb(uint8_t itf,uint8_t id,hid_report_type_t type,uint8_t *buf,uint16_t size) {
    if (type==HID_REPORT_TYPE_FEATURE) {
        if (id>=0xd5 && id<=0xd8) return timing_read(id,buf,size);
        if ((id==PRESET_BASE || id==PRESET_EXTRA || id==PRESET_MANAGE) && size>=PRESET_BYTES) {
            settings_page(id,buf);
            return PRESET_BYTES;
        }
        if (id==0xd3 && size>=32) {
            profile_t p=settings_current();
            memcpy(buf,&p,sizeof(p));
            return sizeof(p);
        }
        if (id==0xd9 && size>=32) {
            settings_read(buf);
            buf[1]=buf[29];
            buf[2]=15; // GET: R2, timing variation, onboard slots, profile manager
            memset(buf+3,0,29);
            return 32;
        }
        if (id==0xd4 && size>=32) { settings_read(buf); return 32; }
        const void *data=NULL;
        uint16_t n=0;
        if (id==2) { data=calibration; n=sizeof(calibration); }
        if (id==0x12) { data=identity; n=sizeof(identity); }
        if (id==0xa3) { data=firmware; n=sizeof(firmware); }
        if (data) { if (n>size) n=size; memcpy(buf,data,n); return n; }
        if (id==0xd2 && size>=40) {
            for(int i=0;i<10;i++) { uint32_t v=GET(USB_OUT+i); memcpy(buf+4*i,&v,4); }
            return 40;
        }
    }
    if(type==HID_REPORT_TYPE_FEATURE && id==0xd0 && size>=60) {
        for(int i=0;i<15;i++) { uint32_t v=GET(i); memcpy(buf+4*i,&v,4); }
        return 60;
    }
    if(type==HID_REPORT_TYPE_FEATURE && id==0xd1 && size>=12) {
        uint32_t v[]={GET(LATE),GET(MAPPED),GET(TEMP10)};
        memcpy(buf,v,sizeof(v));
        return sizeof(v);
    }
    if(type==HID_REPORT_TYPE_INPUT && id==1 && size>=sizeof(last)) {
        memcpy(buf,&last,sizeof(last));
        return sizeof(last);
    }
    return 0;
}
void tud_hid_set_report_cb(uint8_t itf,uint8_t id,hid_report_type_t type,const uint8_t *buf,uint16_t n) {
    if (type==HID_REPORT_TYPE_FEATURE && (id==PRESET_BASE || id==PRESET_EXTRA)) settings_write(id,buf,n);
    if (type==HID_REPORT_TYPE_FEATURE && id==PRESET_MANAGE) settings_manage(buf,n);
    if (type==HID_REPORT_TYPE_FEATURE && id==0xd9) settings_delivery(buf,n);
    if (type==HID_REPORT_TYPE_FEATURE && id==0xd3) settings_set(buf,n);
    if (type!=HID_REPORT_TYPE_OUTPUT) return;
    COUNT(USB_OUT);
    uint16_t motors;
    if (ds4_motors(id,buf,n,&motors)) {
        SET(MOTOR_VALUE,motors);
        COUNT(MOTOR_WRITES);
    }
}
void usb_start(void) {
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac,ESP_MAC_BT));
    for (int i=0;i<6;i++) identity[i]=mac[5-i];
    tinyusb_config_t c=TINYUSB_DEFAULT_CONFIG();
    c.task.xCoreID=0;
    c.descriptor.device=&device;
    last=ds4_encode(NEUTRAL,0);
    c.descriptor.full_speed_config=conf;
    c.descriptor.string=strings;
    c.descriptor.string_count=sizeof(strings)/sizeof(*strings);
    ESP_ERROR_CHECK(tinyusb_driver_install(&c));
}
void usb_update(pad_t p,const motion_t *motion,int64_t now,const uint32_t *early) {
    static uint8_t sequence;
    static input_cache_t sent;
    static uint32_t before_submit;
    if (!tud_hid_ready()) return;
    // A failed IN transfer also makes the endpoint ready. Only suppress a
    // repeat after the completion callback confirms the previous delivery.
    uint32_t completed=__atomic_load_n(&transfers,__ATOMIC_ACQUIRE);
    uint32_t id=GET(MAPPED);
    if (completed!=before_submit && !input_pending(&sent,id,p,motion)) return;
    ds4_t report=ds4_encode(p,sequence);
    ds4_motion(&report,motion,now);
    flight_pad=p;
    start_sample(id,early);
    if (tud_hid_report(1,&report,sizeof(report))) {
        before_submit=completed;
        sent=(input_cache_t){id,p,*motion};
        last=report;
        sequence++;
    }
}

// A CPU reset alone retains the S3 RTC USB mux. Explicitly hand the shared
// internal PHY back to Serial/JTAG so the next bench run needs no cable swap.
void usb_stop(void) {
    tud_disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_ERROR_CHECK(tinyusb_driver_uninstall());
    usb_phy_handle_t phy;
    usb_phy_config_t cfg={.controller=USB_PHY_CTRL_SERIAL_JTAG,.target=USB_PHY_TARGET_INT};
    ESP_ERROR_CHECK(usb_new_phy(&cfg,&phy));
}
