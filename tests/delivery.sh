#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Exercise settings.c against an in-memory NVS namespace, including a legacy
# D3 record with no delivery key. No USB or serial devices are opened.
set -eu
d=.local
cat > "$d/delivery.c" <<'C'
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#include "actions.h"
#include "trace.h"
#include "delivery.h"
uint32_t trace[TRACE_COUNT];
typedef int nvs_handle_t,esp_err_t;
enum {ESP_OK=0,ESP_ERR_NVS_NOT_FOUND,ESP_ERR_NVS_INVALID_LENGTH,ESP_ERR_NVS_TYPE_MISMATCH,NVS_READONLY,NVS_READWRITE};
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
#define ESP_LOGE(...)
#define ESP_LOGW(...)
static profile_t stored;
static uint8_t bytes[2+PRESET_SLOTS*sizeof(preset_t)];
static bool bank_saved;
static uint8_t persisted;
static int profile_writes, mode_writes, commits;
static int nvs_flash_init(void){return ESP_OK;}
static int nvs_open(const char *ns,int mode,nvs_handle_t *h){assert(!strcmp(ns,"ds3studio"));*h=mode;return 0;}
static int nvs_get_blob(int h,const char *key,void *p,size_t *n){
    if (!strcmp(key,"slots1")) {
        if (!bank_saved) return ESP_ERR_NVS_NOT_FOUND;
        assert(*n==sizeof(bytes));memcpy(p,bytes,*n);return 0;
    }
    assert(!strcmp(key,"profile1") && *n==32);memcpy(p,&stored,32);return 0;
}
static int nvs_get_u8(int h,const char *key,uint8_t *v){
    assert(!strcmp(key,"delivery"));*v=persisted;return persisted?0:ESP_ERR_NVS_NOT_FOUND;
}
static int nvs_set_blob(int h,const char *key,const void *p,size_t n){assert(n==sizeof(bytes) && !strcmp(key,"slots1"));memcpy(bytes,p,n);bank_saved=true;profile_writes++;return 0;}
static int nvs_set_u8(int h,const char *key,uint8_t v){
    assert(h==NVS_READWRITE && !strcmp(key,"delivery"));mode_writes++;persisted=v;return 0;
}
static void nvs_close(int h){}
static int nvs_commit(int h){commits++;return 0;}
C
sed -n '/^static portMUX_TYPE/,$p' main/settings.c >> "$d/delivery.c"
cat >> "$d/delivery.c" <<'C'
int main(void){
    stored=DEFAULT_PROFILE;
    stored.dead[1]=7;
    uint8_t status[32],msg[60]={1,BETA};
    settings_load();
    settings_read(status);
    assert(status[29]==NORMAL && status[30]==0 && GET(COMPLETE_ONLY));
    settings_delivery(msg,32);
    settings_read(status);
    assert(status[29]==BETA && status[30]==1 && !GET(COMPLETE_ONLY));
    assert(!mode_writes && !profile_writes);
    settings_commit();
    assert(mode_writes==1 && commits==1 && persisted==BETA && !profile_writes);
    settings_load(); settings_read(status);
    assert(status[29]==BETA && status[30]==0);
    msg[1]=NORMAL;msg[59]=1;
    settings_delivery(msg,60);
    assert(!GET(COMPLETE_ONLY));
    msg[59]=0;settings_delivery(msg,60);
    settings_commit();settings_load();
    profile_t now=settings_current();
    assert(GET(COMPLETE_ONLY) && !memcmp(&now,&stored,32));
    assert(mode_writes==2 && !profile_writes && commits==2 && !settings_version());
    assert(status[31]==11 && !now.turbo);
    settings_sample(true,5,true,NEUTRAL,NEUTRAL,0,1,true,9);
    settings_read(status);assert(status[31]==0x9f);
    settings_sample(true,5,true,NEUTRAL,NEUTRAL,0,2,false,9);
    settings_read(status);assert(status[31]==0x9b);
    uint8_t d3[60]={0};
    memcpy(d3,&now,sizeof(now));
    d3[30]=11;
    settings_set(d3,32);
    assert(!settings_version());
    d3[30]=8; d3[31]=0x96;
    settings_set(d3,60);
    assert(settings_version()==1 && settings_current().turbo==8);
    settings_commit();settings_load();
    now.turbo=8; now.options=0x96;
    profile_t restored=settings_current();
    assert(profile_writes==1 && !memcmp(&restored,&now,sizeof(now)));
    d3[30]=TURBO_R2|TURBO_VARY|8;
    settings_set(d3,32);
    settings_commit();settings_load();
    now.turbo=TURBO_R2|TURBO_VARY|8;
    restored=settings_current();
    assert(profile_writes==2 && !memcmp(&restored,&now,sizeof(now)));
    assert(stored.turbo==0 && !settings_multiple() && !settings_cycle(1));
    uint8_t page[60], ext[60];
    settings_page(PRESET_BASE,page);
    settings_page(PRESET_EXTRA,ext);
    assert(page[0]==1 && !page[1] && page[2]==1 && !memcmp(page+10,&now,32));
    extra_t neutral=DEFAULT_EXTRA;
    assert(!memcmp(ext+10,&neutral,38));
    page[1]=ext[1]=2; page[2]=ext[2]=23; // transaction
    ext[10]=1; ext[47]=1; // Cross toggle + notifications
    settings_write(PRESET_EXTRA,ext,60);
    assert(!settings_multiple());
    settings_write(PRESET_BASE,page,60);
    assert(!settings_multiple());
    ext[2]++;
    settings_write(PRESET_EXTRA,ext,60);
    assert(!settings_multiple());
    ext[2]--;
    settings_write(PRESET_BASE,page,60);
    ext[47]=2;
    settings_write(PRESET_EXTRA,ext,60);
    assert(!settings_multiple());
    ext[47]=1;
    settings_write(PRESET_BASE,page,60);
    settings_write(PRESET_EXTRA,ext,60);
    assert(settings_slot()==2 && settings_multiple() && settings_preset().extra.notify);
    settings_indicators(1,true);
    uint8_t info[60];settings_page(PRESET_BASE,info);
    assert(info[1]==2 && info[2]==5 && info[3]==1 && info[4]==1);
    uint32_t v=settings_version();
    settings_set(d3,32);
    assert(v==settings_version()); // older app cannot clobber advanced options
    settings_write(PRESET_BASE,info,60);
    assert(settings_cycle(-1) && settings_slot()==0);
    settings_write(PRESET_EXTRA,ext,60);
    assert(settings_slot()==0 && settings_preset().extra.toggles[0]==0);
    settings_page(PRESET_BASE,info);
    assert(info[3]==0 && info[4]==0);
    assert(settings_cycle(1) && settings_slot()==2);
    assert(settings_cycle(1) && settings_slot()==0);
    assert(settings_cycle(-1) && settings_slot()==2);
    assert(profile_writes==2);
    settings_commit();settings_load();
    assert(settings_slot()==2 && settings_preset().extra.toggles[0]==1 && stored.turbo==0);
    bytes[0]=PRESET_SLOTS;settings_load();settings_read(status);
    assert(status[4]==3 && !settings_multiple() && settings_slot()==0);
    puts("PASS atomic slot writes, migration, corrupt bank, sparse cycling and restart");
    puts("PASS R2 selection survives disconnect");
    puts("PASS R1 Turbo capability, validation and disconnect persistence");
    puts("PASS legacy settings, live mode switch, padded writes, disconnect persistence and profile isolation");
}
C
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink "$d/delivery.c" -o "$d/delivery"
"$d/delivery"
