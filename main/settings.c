// SPDX-License-Identifier: AGPL-3.0-or-later
#include <string.h>
#include "settings.h"
#include "actions.h"
#include "trace.h"
#include "delivery.h"
#include "freertos/FreeRTOS.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"

static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
typedef struct {
    uint8_t slot, occupied;
    preset_t slots[PRESET_SLOTS];
} bank_t;
static bank_t active,saved;
static uint32_t version;
static bool storage,dirty,invalid;
static uint8_t status[32], saved_mode=NORMAL;
static uint16_t latched;
static bool shifted;
// One staged write per receiver. No intermediate state is visible to the game.
enum { HEADER=10 };
static uint8_t pending[HEADER];
static profile_t staged;

static bool valid_bank(const bank_t *b) {
    if (b->slot>=PRESET_SLOTS || b->occupied>>PRESET_SLOTS || !(b->occupied&(1<<b->slot))) return false;
    for (unsigned i=0;i<PRESET_SLOTS;i++) {
        const preset_t *p=&b->slots[i];
        if ((b->occupied&(1<<i)) && (!valid_profile(&p->base) || !valid_extra(&p->base,&p->extra))) return false;
    }
    return true;
}

static esp_err_t read_bank(nvs_handle_t h) {
    bank_t b;
    size_t n=sizeof(b);
    esp_err_t err=nvs_get_blob(h,"slots1",&b,&n);
    if (err==ESP_ERR_NVS_NOT_FOUND) {
        // Preserve the v0.2 snapshot for rollback. Migrate on the first edit.
        profile_t p;
        n=sizeof(p);
        err=nvs_get_blob(h,"profile1",&p,&n);
        if (err==ESP_OK) {
            if (n==sizeof(p) && valid_profile(&p)) active.slots[0].base=p;
            else invalid=true;
        }
    } else if (err==ESP_OK) {
        if (n==sizeof(b) && valid_bank(&b)) active=b;
        else invalid=true;
    }
    return err;
}

// Only open the bridge namespace. Never erase/reformat an existing partition
// on initialization failure. Perform flash I/O outside the radio session.
void settings_load(void) {
    active=(bank_t){.occupied=1};
    active.slots[0]=(preset_t){DEFAULT_PROFILE,DEFAULT_EXTRA};
    saved_mode=NORMAL;
    pending[0]=0;
    invalid=dirty=false;
    SET(COMPLETE_ONLY,1);
    esp_err_t err=nvs_flash_init();
    nvs_handle_t h;
    if (err==ESP_OK) {
        err=nvs_open("ds3studio",NVS_READONLY,&h);
        if (err==ESP_OK) {
            err=read_bank(h);
            uint8_t mode;
            if (nvs_get_u8(h,"delivery",&mode)==ESP_OK && mode==BETA) {
                saved_mode=BETA;
                SET(COMPLETE_ONLY,0);
            }
            nvs_close(h);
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
        if (dirty) err=nvs_set_blob(h,"slots1",&active,sizeof(active));
        if (err==ESP_OK && mode!=saved_mode) err=nvs_set_u8(h,"delivery",mode);
        if (err==ESP_OK) err=nvs_commit(h);
        nvs_close(h);
    }
    if (err!=ESP_OK) ESP_LOGE("studio","Profile save failed: %s",esp_err_to_name(err));
}

preset_t settings_preset(void) {
    portENTER_CRITICAL(&mux);
    preset_t p=active.slots[active.slot];
    portEXIT_CRITICAL(&mux);
    return p;
}

profile_t settings_current(void) { return settings_preset().base; }

uint32_t settings_version(void) {
    return __atomic_load_n(&version,__ATOMIC_ACQUIRE);
}

uint8_t settings_slot(void) {
    portENTER_CRITICAL(&mux);
    uint8_t slot=active.slot;
    portEXIT_CRITICAL(&mux);
    return slot;
}

bool settings_multiple(void) {
    portENTER_CRITICAL(&mux);
    unsigned mask=active.occupied;
    portEXIT_CRITICAL(&mux);
    return (mask&(mask-1))!=0;
}

void settings_indicators(uint16_t buttons,bool layer) {
    portENTER_CRITICAL(&mux);
    latched=buttons;
    shifted=layer;
    portEXIT_CRITICAL(&mux);
}

// Caller holds mux. A physical shortcut also invalidates staged USB writes.
static void changed(void) {
    dirty=invalid || memcmp(&active,&saved,sizeof(saved))!=0;
    pending[0]=0;
    shifted=false;
    latched=0;
    __atomic_add_fetch(&version,1,__ATOMIC_RELEASE);
}

bool settings_cycle(int direction) {
    bool moved=false;
    portENTER_CRITICAL(&mux);
    unsigned slot=active.slot;
    for (unsigned i=1;i<PRESET_SLOTS;i++) {
        slot=(slot+(direction<0 ? PRESET_SLOTS-1 : 1))%PRESET_SLOTS;
        if (active.occupied&(1<<slot)) {
            active.slot=slot;
            changed();
            moved=true;
            break;
        }
    }
    portEXIT_CRITICAL(&mux);
    return moved;
}

void settings_set(const uint8_t *buf,size_t n) {
    profile_t p;
    if (n==PRESET_BYTES) {
        for (size_t i=sizeof(p);i<n;i++) if (buf[i]) return;
    } else if (n!=sizeof(p)) return;
    memcpy(&p,buf,sizeof(p));
    if (!valid_profile(&p)) return;
    portENTER_CRITICAL(&mux);
    preset_t *slot=&active.slots[active.slot];
    // An older app cannot display advanced settings. Never silently combine them.
    extra_t neutral=DEFAULT_EXTRA;
    if (!memcmp(&slot->extra,&neutral,sizeof(neutral))) {
        slot->base=p;
        changed();
    }
    portEXIT_CRITICAL(&mux);
}

void settings_page(uint8_t id,uint8_t *buf) {
    memset(buf,0,PRESET_BYTES);
    portENTER_CRITICAL(&mux);
    const preset_t *p=&active.slots[active.slot];
    buf[0]=1;
    buf[1]=active.slot;
    buf[2]=active.occupied;
    buf[3]=shifted;
    memcpy(buf+4,&latched,2);
    uint32_t revision=settings_version();
    memcpy(buf+6,&revision,4);
    if (id==PRESET_BASE) memcpy(buf+HEADER,&p->base,sizeof(p->base));
    else memcpy(buf+HEADER,&p->extra,sizeof(p->extra));
    portEXIT_CRITICAL(&mux);
}

// Both SET pages carry the same slot, transaction ID and observed revision.
// 60 bytes stays within the existing maximum Windows HID feature size.
void settings_write(uint8_t id,const uint8_t *buf,size_t n) {
    portENTER_CRITICAL(&mux);
    bool staged_ok=pending[0] && n==PRESET_BYTES && !memcmp(buf,pending,HEADER);
    pending[0]=0;
    if (n!=PRESET_BYTES || buf[0]!=1 || buf[1]>=PRESET_SLOTS) goto done;
    uint32_t revision;
    memcpy(&revision,buf+6,4);
    if (revision!=settings_version()) goto done;
    size_t used=HEADER+(id==PRESET_BASE ? sizeof(profile_t) : sizeof(extra_t));
    for (size_t i=used;i<n;i++) if (buf[i]) goto done;
    if (id==PRESET_BASE) {
        memcpy(&staged,buf+HEADER,sizeof(staged));
        if (valid_profile(&staged)) memcpy(pending,buf,HEADER);
    } else if (id==PRESET_EXTRA && staged_ok) {
        extra_t e;
        memcpy(&e,buf+HEADER,sizeof(e));
        if (valid_extra(&staged,&e)) {
            active.slot=buf[1];
            active.occupied|=1<<active.slot;
            active.slots[active.slot]=(preset_t){staged,e};
            changed();
        }
    }
done:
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
