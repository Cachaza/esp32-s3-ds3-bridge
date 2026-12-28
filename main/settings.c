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
// Labels live beside the bank, so slots1 stays readable by older firmware.
typedef uint8_t label_t[LABEL_BYTES];
static label_t labels[PRESET_SLOTS],saved_labels[PRESET_SLOTS];
// Each stored label carries the settings it names. If older firmware edits
// a slot, or power fails between the two writes, that label no longer matches.
typedef struct {
    label_t labels[PRESET_SLOTS];
    preset_t slots[PRESET_SLOTS];
} label_record_t;
_Static_assert(sizeof(label_record_t)==258,"Stored label layout");
static uint32_t version;
static bool storage,dirty,invalid;
static uint8_t status[32], saved_mode=NORMAL;
static uint16_t latched;
static bool shifted;
// One staged write per receiver. No intermediate state is visible to the game.
enum { HEADER=10 };
static uint8_t pending[HEADER];
static profile_t staged;
static label_t staged_label;

// UTF-8 per RFC 3629, either NUL-padded or using all 16 bytes.
static bool valid_label(const uint8_t *s) {
    unsigned i=0;
    while (i<LABEL_BYTES && s[i]) {
        uint8_t c=s[i++];
        // Match Studio's single-line label policy (C0, DEL and C1).
        if (c<0x20 || c==0x7f || (c==0xc2 && i<LABEL_BYTES && s[i]<0xa0)) return false;
        if (c<0x80) continue;
        if (c<0xc2 || c>0xf4) return false;
        unsigned more=c<0xe0 ? 1 : c<0xf0 ? 2 : 3;
        // The first continuation excludes overlong forms, surrogates and >U+10FFFF.
        uint8_t low=c==0xe0 ? 0xa0 : c==0xf0 ? 0x90 : 0x80;
        uint8_t high=c==0xed ? 0x9f : c==0xf4 ? 0x8f : 0xbf;
        while (more--) {
            if (i==LABEL_BYTES || s[i]<low || s[i]>high) return false;
            i++;
            low=0x80; high=0xbf;
        }
    }
    while (i<LABEL_BYTES) if (s[i++]) return false;
    return true;
}

static bool valid_bank(const bank_t *b) {
    if (b->slot>=PRESET_SLOTS || b->occupied>>PRESET_SLOTS || !(b->occupied&(1<<b->slot))) return false;
    for (unsigned i=0;i<PRESET_SLOTS;i++) {
        const preset_t *p=&b->slots[i];
        if ((b->occupied&(1<<i)) && (!valid_profile(&p->base) || !valid_extra(&p->base,&p->extra))) return false;
    }
    return true;
}

// A missing, damaged or outdated label only loses the name, never settings.
static void read_labels(nvs_handle_t h) {
    label_record_t r;
    size_t n=sizeof(r);
    if (nvs_get_blob(h,"labels1",&r,&n)!=ESP_OK || n!=sizeof(r)) return;
    for (unsigned i=0;i<PRESET_SLOTS;i++)
        if ((active.occupied&(1<<i)) && valid_label(r.labels[i]) &&
            !memcmp(&r.slots[i],&active.slots[i],sizeof(preset_t)))
            memcpy(labels[i],r.labels[i],LABEL_BYTES);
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
        if (n==sizeof(b) && valid_bank(&b)) {
            active=b;
            read_labels(h);
        } else invalid=true;
    }
    return err;
}

// Only open the bridge namespace. Never erase/reformat an existing partition
// on initialization failure. Perform flash I/O outside the radio session.
void settings_load(void) {
    active=(bank_t){.occupied=1};
    active.slots[0]=(preset_t){DEFAULT_PROFILE,DEFAULT_EXTRA};
    memset(labels,0,sizeof(labels));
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
    memcpy(saved_labels,labels,sizeof(labels));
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
        // Last, so a full partition cannot cost settings. NVS skips the
        // write when the record is unchanged, such as after only cycling.
        if (err==ESP_OK && dirty) {
            label_record_t r;
            memcpy(r.labels,labels,sizeof(labels));
            memcpy(r.slots,active.slots,sizeof(r.slots));
            err=nvs_set_blob(h,"labels1",&r,sizeof(r));
            if (err==ESP_OK) err=nvs_commit(h);
        }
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
    dirty=invalid || memcmp(&active,&saved,sizeof(saved))!=0 || memcmp(labels,saved_labels,sizeof(labels))!=0;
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
        memset(labels[active.slot],0,LABEL_BYTES); // may be a different profile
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
    if (id==PRESET_MANAGE) memcpy(buf+HEADER,labels,sizeof(labels));
    else if (id==PRESET_BASE) memcpy(buf+HEADER,&p->base,sizeof(p->base));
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
    // DA may carry a label after the base: a 1, then its 16 bytes.
    const uint8_t *label=NULL;
    if (id==PRESET_BASE && buf[used]==1) {
        label=buf+used+1;
        if (!valid_label(label)) goto done;
        used+=1+LABEL_BYTES;
    }
    for (size_t i=used;i<n;i++) if (buf[i]) goto done;
    if (id==PRESET_BASE) {
        memcpy(&staged,buf+HEADER,sizeof(staged));
        memset(staged_label,0,LABEL_BYTES);
        if (label) memcpy(staged_label,label,LABEL_BYTES);
        if (valid_profile(&staged)) memcpy(pending,buf,HEADER);
    } else if (id==PRESET_EXTRA && staged_ok) {
        extra_t e;
        memcpy(&e,buf+HEADER,sizeof(e));
        if (valid_extra(&staged,&e)) {
            active.slot=buf[1];
            active.occupied|=1<<active.slot;
            active.slots[active.slot]=(preset_t){staged,e};
            memcpy(labels[active.slot],staged_label,LABEL_BYTES);
            changed();
        }
    }
done:
    portEXIT_CRITICAL(&mux);
}

static void copy_slot(unsigned to,unsigned from) {
    active.slots[to]=active.slots[from];
    memcpy(labels[to],labels[from],LABEL_BYTES);
}

// Caller holds mux and has checked the packet. False leaves the bank untouched.
static bool manage(uint8_t op,uint8_t from,uint8_t to,const uint8_t *label) {
    uint8_t a=1<<from, b=1<<to;
    bool used=active.occupied&a;
    if (op!=MANAGE_SWAP && !used) return false;
    switch (op) {
    case MANAGE_RENAME:
        memcpy(labels[from],label,LABEL_BYTES);
        return true;
    case MANAGE_SWAP: {
        preset_t p=active.slots[from];
        label_t l;
        memcpy(l,labels[from],LABEL_BYTES);
        copy_slot(from,to);
        active.slots[to]=p;
        memcpy(labels[to],l,LABEL_BYTES);
        if (used!=!!(active.occupied&b)) active.occupied^=a|b;
        // Keep playing the same settings at their new position.
        if (active.slot==from) active.slot=to;
        else if (active.slot==to) active.slot=from;
        return true;
    }
    case MANAGE_COPY:
        if (active.occupied&b) return false;
        copy_slot(to,from);
        active.occupied|=b;
        return true;
    case MANAGE_CLEAR:
        if (active.occupied==a) return false;
        active.occupied&=~a;
        memset(&active.slots[from],0,sizeof(preset_t));
        memset(labels[from],0,LABEL_BYTES);
        if (active.slot==from)
            for (active.slot=0;!(active.occupied&(1<<active.slot));) active.slot++;
        return true;
    case MANAGE_ACTIVATE:
        active.slot=from;
        return true;
    }
    return false;
}

void settings_manage(const uint8_t *buf,size_t n) {
    if (n!=PRESET_BYTES || buf[0]!=1) return;
    uint8_t op=buf[1], from=buf[2], to=buf[3];
    bool pair=op==MANAGE_SWAP || op==MANAGE_COPY;
    if (op<MANAGE_RENAME || op>MANAGE_ACTIVATE || from>=PRESET_SLOTS || to>=PRESET_SLOTS ||
        (pair ? from==to : to!=0) || buf[4] || buf[5]) return;
    const uint8_t *label=buf+HEADER;
    size_t used=HEADER;
    if (op==MANAGE_RENAME) {
        if (!valid_label(label)) return;
        used+=LABEL_BYTES;
    }
    for (size_t i=used;i<n;i++) if (buf[i]) return;
    uint32_t revision;
    memcpy(&revision,buf+6,4);
    portENTER_CRITICAL(&mux);
    if (revision==settings_version() && manage(op,from,to,label)) changed();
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
