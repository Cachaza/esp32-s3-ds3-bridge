// SPDX-License-Identifier: AGPL-3.0-or-later
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "esp_hidh.h"
#include "esp_hid_gap.h"
#include "esp_hidh_gattc.h"
#include "nvs_flash.h"
#include "receiver.h"
#include "xbox.h"

static QueueHandle_t samples;
static atomic_bool closed;
static esp_bd_addr_t peer;

static void hid_event(void *arg,esp_event_base_t base,int32_t id,void *event) {
    esp_hidh_event_data_t *e=event;
    // Serialized on the IDF HID event loop. Device handles belong to IDF.
    static esp_hidh_dev_t *accepted;
    static bool warned;
    if (id==ESP_HIDH_OPEN_EVENT) {
        esp_hidh_dev_t *d=e->open.dev;
        if (!d || e->open.status!=ESP_OK ||
            !xbox_model(esp_hidh_dev_vendor_id_get(d),esp_hidh_dev_product_id_get(d))) {
            puts("Unsupported or missing Xbox BLE PnP ID.");
            atomic_store(&closed,true);
            return;
        }
        accepted=d;
        puts("Xbox BLE HID open. Move a stick.");
    } else if (id==ESP_HIDH_CLOSE_EVENT) {
        accepted=NULL;
        atomic_store(&closed,true);
    } else if (id==ESP_HIDH_INPUT_EVENT && accepted && e->input.dev==accepted) {
        pad_t p;
        if (xbox_input(&p,e->input.report_id,e->input.data,e->input.length))
            xQueueOverwrite(samples,&p);
        else if (!warned) {
            warned=true;
            printf("Ignored HID report id=%u bytes=%u\n",e->input.report_id,e->input.length);
        }
    }
}

bool connect_pad(void) {
    // One current state, never replay a backlog after USB enumeration.
    samples=xQueueCreate(1,sizeof(pad_t));
    if (!samples) return false;
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_hid_gap_init(HIDH_BLE_MODE));
    ESP_ERROR_CHECK(esp_ble_gattc_register_callback(esp_hidh_gattc_event_handler));
    uint8_t auth=ESP_LE_AUTH_REQ_SC_BOND, io=ESP_IO_CAP_NONE;
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE,&auth,sizeof(auth)));
    ESP_ERROR_CHECK(esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE,&io,sizeof(io)));
    // Event stack and 5 second scan follow ESP-IDF 6.1 esp_hid_host.
    esp_hidh_config_t config={.callback=hid_event,.event_stack_size=4096};
    ESP_ERROR_CHECK(esp_hidh_init(&config));
    for (;;) {
        puts("Put one Xbox controller in pairing mode and tap BOOT to scan.");
        while (gpio_get_level(GPIO_NUM_0)) vTaskDelay(1);
        while (!gpio_get_level(GPIO_NUM_0)) vTaskDelay(1);
        esp_hid_scan_result_t *results=NULL, *match=NULL;
        size_t count=0;
        ESP_ERROR_CHECK(esp_hid_scan(5,&count,&results));
        for (esp_hid_scan_result_t *r=results;r;r=r->next) {
            if (r->transport!=ESP_HID_TRANSPORT_BLE || !r->name ||
                strcmp(r->name,"Xbox Wireless Controller")) continue;
            if (match) { match=NULL; break; }
            match=r;
        }
        uint8_t type=0;
        bool found=match!=NULL;
        if (found) {
            memcpy(peer,match->bda,sizeof(peer));
            type=match->ble.addr_type;
        }
        esp_hid_scan_results_free(results);
        if (!found) { puts("Expected exactly one Xbox Wireless Controller."); continue; }
        return esp_hidh_dev_open(peer,ESP_HID_TRANSPORT_BLE,type)!=NULL;
    }
}

bool read_pad(pad_t *p,bool *updated) {
    *updated=xQueueReceive(samples,p,1)==pdTRUE;
    return !atomic_load(&closed);
}

void stop_pad(void) {
    esp_ble_gap_disconnect(peer);
}
