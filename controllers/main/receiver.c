// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "receiver.h"
#include "trace.h"
#include "timing.h"
#include "motion.h"
#include "settings.h"

uint32_t trace[TRACE_COUNT];
void usb_start(void);
void usb_stop(void);
void usb_update(pad_t,const motion_t *,int64_t,const uint32_t *);

void app_main(void) {
    setvbuf(stdin,NULL,_IONBF,0);
    setvbuf(stdout,NULL,_IONBF,0);
    ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_0,GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_set_pull_mode(GPIO_NUM_0,GPIO_PULLUP_ONLY));
    settings_load();
    if (!connect_pad()) {
        puts("Connection failed. Reset to retry.");
        return;
    }
    const motion_t motion={0};
    pad_t raw=NEUTRAL, mapped=NEUTRAL;
    bool mounted=false;
    uint32_t version=0;
    while (gpio_get_level(GPIO_NUM_0)) {
        bool updated=false;
        if (!read_pad(&raw,&updated)) break;
        // BLE HID and simple Classic reports can be change-only. Silence
        // is not a disconnect. The transport owns link supervision.
        uint32_t current=settings_version();
        if (updated || (mounted && version!=current)) {
            if (updated) {
                COUNT(MAPPED);
                stamp_input(GET(MAPPED));
            }
            version=current;
            profile_t profile=settings_current();
            mapped=transform(raw,&profile,0);
            settings_sample(true,0xff,false,raw,mapped,0,GET(MAPPED));
            if (!mounted) {
                puts("Valid input. Switching to USB gamepad.");
                usb_start();
                mounted=true;
            }
        }
        if (mounted) usb_update(mapped,&motion,esp_timer_get_time(),NULL);
    }
    if (mounted) {
        usb_update(NEUTRAL,&motion,esp_timer_get_time(),NULL);
        vTaskDelay(pdMS_TO_TICKS(20)); // Same USB drain as the DS3 session.
    }
    stop_pad();
    if (mounted) usb_stop();
    settings_commit();
    while (!gpio_get_level(GPIO_NUM_0)) vTaskDelay(1);
    esp_restart();
}
