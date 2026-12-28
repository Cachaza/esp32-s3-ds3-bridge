// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include "classic_spp.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "hal/temperature_sensor_ll.h"
#include "receiver.h"
#include "target.h"
#include "trace.h"

extern int16_t phy_get_tsens_value(void);
static int64_t next_check;

static unsigned target(uint8_t addr[6]) {
    char line[sizeof("ds4 00:00:00:00:00:00")-1];
    size_t n=0;
    puts("Type ds4, ds5 or pro, a space, then your pad's Bluetooth address (six hex pairs with colons).");
    for (;;) {
        int c=getchar();
        if (c==EOF) { clearerr(stdin); vTaskDelay(1); continue; }
        if (c=='\r' || c=='\n') {
            if (!n) continue;
            unsigned model=parse_target(line,n,addr);
            if (model) return model;
            puts("Invalid controller or address. Try again.");
            n=0;
        } else if (n<sizeof(line)) line[n++]=c;
        else n=sizeof(line)+1; // reject overlong lines in full
    }
}

bool connect_pad(void) {
    uint8_t address[6];
    unsigned model=target(address);
    classic_spp_config_t c=CLASSIC_SPP_CONFIG_DEFAULT();
    c.device_name="S3 HID";
    c.class_of_device=0x0104;
    c.discoverable=false;
    c.tx_power=0;
    c.rx_buffer_size=1024;
    c.tx_buffer_size=256;
    ESP_ERROR_CHECK(classic_spp_start(&c));
    puts("Attempting one outbound Basic Rate connection.");
    // The pinned driver bounds paging to 10 seconds, L2CAP setup to
    // 4000 frames (5 s). No retry, inbound paging or DS3 pairing writes.
    esp_err_t err=classic_spp_connect(address,model,portMAX_DELAY);
    printf("HID: %s page=%lu setup=%lu control=%lu interrupt=%lu\n",
           esp_err_to_name(err),GET(PEERS),GET(LMP_SETUP),GET(CONTROL),GET(INTERRUPT));
    if (err!=ESP_OK) { stop_pad(); return false; }
    puts("Move a stick. USB waits for a valid report. BOOT stops.");
    return true;
}

bool read_pad(pad_t *pad,bool *updated) {
    int got=classic_spp_read(pad,sizeof(*pad),1);
    if (got<0 || (got && got!=sizeof(*pad)) || !classic_spp_is_connected()) return false;
    *updated=got==sizeof(*pad);
    int64_t now=esp_timer_get_time();
    if (now>=next_check) {
        // Same 60 C bench trip and 250 ms monitoring cadence as the DS3.
        if (10*phy_get_tsens_value()-temperature_sensor_ll_load_calib_param()>=600) return false;
        next_check=now+250000;
        uint32_t bad=GET(INVALID);
        if (!GET(INPUTS) && bad) {
            printf("Unsupported report id=%lu bytes=%lu\n",bad&255,bad>>8);
            SET(INVALID,0);
        }
    }
    return true;
}

void stop_pad(void) {
    classic_spp_stop();
}
