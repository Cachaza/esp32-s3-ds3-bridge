// SPDX-License-Identifier: AGPL-3.0-or-later
#include <string.h>
#include "settings.h"
#include "trace.h"
#include "delivery.h"
#include "freertos/FreeRTOS.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static profile_t active,saved;
static uint32_t version;
static bool storage,dirty,invalid;
static uint8_t status[32], saved_mode=NORMAL;

// Only open the bridge namespace. Never erase/reformat an existing partition
// on initialization failure. Perform flash I/O outside the radio session.
void settings_load(void) {
    active=DEFAULT_PROFILE;
    SET(COMPLETE_ONLY,1);
    esp_err_t err=nvs_flash_init();
    nvs_handle_t h;
    if (err==ESP_OK) {
        err=nvs_open("ds3studio",NVS_READONLY,&h);
        if (err==ESP_OK) {
            profile_t p;
            size_t n=sizeof(p);
            err=nvs_get_blob(h,"profile1",&p,&n);
            uint8_t mode;
            if (nvs_get_u8(h,"delivery",&mode)==ESP_OK && mode==BETA) {
                saved_mode=BETA;
                SET(COMPLETE_ONLY,0);
            }
            nvs_close(h);
            if (err==ESP_OK) {
                if (n==sizeof(p) && valid_profile(&p)) active=p;
                else invalid=true;
            }
        }
        if (err==ESP_ERR_NVS_INVALID_LENGTH || err==ESP_ERR_NVS_TYPE_MISMATCH) { invalid=true; err=ESP_OK; }
        if (err==ESP_ERR_NVS_NOT_FOUND) err=ESP_OK;
    }
    storage=err==ESP_OK;
    if (!storage) ESP_LOGW("studio","Volatile settings: %s",esp_err_to_name(err));
    saved=active;
}

void settings_commit(void) {
    uint8_t mode=GET(COMPLETE_ONLY)?NORMAL:BETA;
    if (!storage || (!dirty && mode==saved_mode)) return;
    nvs_handle_t h;
    esp_err_t err=nvs_open("ds3studio",NVS_READWRITE,&h);
    if (err==ESP_OK) {
        if (dirty) err=nvs_set_blob(h,"profile1",&active,sizeof(active));
        if (err==ESP_OK && mode!=saved_mode) err=nvs_set_u8(h,"delivery",mode);
        if (err==ESP_OK) err=nvs_commit(h);
        nvs_close(h);
    }
    if (err!=ESP_OK) ESP_LOGE("studio","Profile save failed: %s",esp_err_to_name(err));
}

profile_t settings_current(void) {
    portENTER_CRITICAL(&mux);
    profile_t p=active;
    portEXIT_CRITICAL(&mux);
    return p;
}

uint32_t settings_version(void) {
    return __atomic_load_n(&version,__ATOMIC_ACQUIRE);
}

void settings_set(const uint8_t *buf,size_t n) {
    profile_t p;
    // Windows HidD_SetFeature may pad to the largest feature (D0).
    if (n==60) {
        for (size_t i=sizeof(p);i<n;i++) if (buf[i]) return;
    } else if (n!=sizeof(p)) return;
    memcpy(&p,buf,sizeof(p));
    if (!valid_profile(&p)) return;
    portENTER_CRITICAL(&mux);
    active=p;
    dirty=invalid || memcmp(&p,&saved,sizeof(p))!=0;
    __atomic_add_fetch(&version,1,__ATOMIC_RELEASE);
    portEXIT_CRITICAL(&mux);
}

void settings_sample(bool live,uint8_t battery,bool calibrated,pad_t raw,pad_t out,int16_t yaw,uint32_t count,bool turbo_active,uint8_t hz) {
    _Static_assert(sizeof(pad_t)==9,"Studio input layout");
    uint8_t b[32]={1,live,battery,calibrated};
    b[31]=live ? (hz<<4) | (turbo_active ? 4 : 0) : 0;
    memcpy(b+5,&raw,9); memcpy(b+14,&out,9);
    memcpy(b+23,&yaw,2); memcpy(b+25,&count,4);
    portENTER_CRITICAL(&mux);
    memcpy(status,b,sizeof(b));
    portEXIT_CRITICAL(&mux);
}
void settings_delivery(const uint8_t *buf,size_t n) {
    if (valid_delivery(buf,n)) SET(COMPLETE_ONLY,buf[1]==NORMAL);
}
void settings_read(uint8_t *buf) {
    portENTER_CRITICAL(&mux);
    memcpy(buf,status,sizeof(status));
    buf[31]|=0x0b; // Rate, PS shortcut and extended options. Bit 2 is live state.
    buf[29]=GET(COMPLETE_ONLY)?NORMAL:BETA;
    buf[30]=!storage?2:buf[29]!=saved_mode;
    buf[4]=!storage?2:dirty?1:invalid?3:0;
    portEXIT_CRITICAL(&mux);
}
