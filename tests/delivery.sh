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
static uint8_t names[258];
static size_t names_size;
static bool names_fail;
static int name_writes;
static uint8_t persisted;
static int profile_writes, mode_writes, commits;
static int nvs_flash_init(void){return ESP_OK;}
static int nvs_open(const char *ns,int mode,nvs_handle_t *h){assert(!strcmp(ns,"ds3studio"));*h=mode;return 0;}
static int nvs_get_blob(int h,const char *key,void *p,size_t *n){
    if (!strcmp(key,"slots1")) {
        if (!bank_saved) return ESP_ERR_NVS_NOT_FOUND;
        assert(*n==sizeof(bytes));memcpy(p,bytes,*n);return 0;
    }
    if (!strcmp(key,"labels1")) {
        if (!names_size) return ESP_ERR_NVS_NOT_FOUND;
        if (*n<names_size) return ESP_ERR_NVS_INVALID_LENGTH;
        *n=names_size;memcpy(p,names,*n);return 0;
    }
    assert(!strcmp(key,"profile1") && *n==32);memcpy(p,&stored,32);return 0;
}
static int nvs_get_u8(int h,const char *key,uint8_t *v){
    assert(!strcmp(key,"delivery"));*v=persisted;return persisted?0:ESP_ERR_NVS_NOT_FOUND;
}
static int nvs_set_blob(int h,const char *key,const void *p,size_t n){
    if (!strcmp(key,"labels1")) {
        assert(n==sizeof(names));
        if (names_fail) return ESP_ERR_NVS_NOT_FOUND;
        memcpy(names,p,n);names_size=n;name_writes++;return 0;
    }
    assert(n==sizeof(bytes) && !strcmp(key,"slots1"));memcpy(bytes,p,n);bank_saved=true;profile_writes++;return 0;}
static int nvs_set_u8(int h,const char *key,uint8_t v){
    assert(h==NVS_READWRITE && !strcmp(key,"delivery"));mode_writes++;persisted=v;return 0;
}
static void nvs_close(int h){}
static int nvs_commit(int h){commits++;return 0;}
C
sed -n '/^static portMUX_TYPE/,$p' main/settings.c >> "$d/delivery.c"
cat >> "$d/delivery.c" <<'C'
// Reports as the host sends them. Offsets are spelled out on purpose.
static void put_revision(uint8_t *b,uint32_t v){for(int i=0;i<4;i++)b[6+i]=v>>(8*i);}
static void request(uint8_t *b,int op,int from,int to,const char *name){
    memset(b,0,60);
    b[0]=1;b[1]=op;b[2]=from;b[3]=to;put_revision(b,settings_version());
    if(name)memcpy(b+10,name,strlen(name));
}
static bool send(const uint8_t *b,size_t n){
    uint8_t before[3][60],after[3][60];
    bank_t bank=active;
    uint32_t v=settings_version();
    for(int i=0;i<3;i++)settings_page(0xda+i,before[i]);
    settings_manage(b,n);
    if(settings_version()==v){
        for(int i=0;i<3;i++)settings_page(0xda+i,after[i]);
        assert(!memcmp(before,after,sizeof(after)) && !memcmp(&bank,&active,sizeof(bank)));
        return false;
    }
    assert(settings_version()==v+1);
    return true;
}
static bool run(int op,int from,int to,const char *name){
    uint8_t b[60];request(b,op,from,to,name);return send(b,60);
}
static void expect(int slot,int mask,const char *a,const char *b,const char *c){
    uint8_t p[60],base[60],want[48]={0};
    const char *s[]={a,b,c};
    settings_page(0xdc,p);settings_page(0xda,base);
    for(int i=0;i<3;i++)memcpy(want+16*i,s[i],strlen(s[i]));
    assert(!memcmp(p,base,10) && p[0]==1 && p[1]==slot && p[2]==mask);
    assert(!memcmp(p+10,want,48) && !p[58] && !p[59]);
}
static void stage(int slot,int gain,const char *name,uint8_t *a,uint8_t *b){
    profile_t p=DEFAULT_PROFILE;extra_t e=DEFAULT_EXTRA;
    p.gain=gain;
    memset(a,0,60);a[0]=1;a[1]=slot;a[2]=gain;put_revision(a,settings_version());
    memcpy(b,a,60);memcpy(a+10,&p,32);memcpy(b+10,&e,38);
    if(name){a[42]=1;memcpy(a+43,name,strlen(name));}
}
static bool store(int slot,int gain,const char *name){
    uint8_t a[60],b[60];uint32_t v=settings_version();
    stage(slot,gain,name,a,b);
    settings_write(0xda,a,60);settings_write(0xdb,b,60);
    return settings_version()!=v;
}
static void restart(void){settings_commit();settings_load();}
static void test_manager(void){
    uint8_t b[60],a[60],status[32];
    const char *full="1234567890\xf0\x9f\x8e\xae\xc3\xa9"; // 16 bytes
    memset(names,0,sizeof(names));names_size=0;bank_saved=false;
    stored=DEFAULT_PROFILE;settings_load();
    expect(0,1,"","","");
    assert(!run(4,0,0,NULL)); // last occupied slot
    assert(!run(1,1,0,"x") && !run(3,1,2,NULL) && !run(5,1,0,NULL) && !run(4,1,0,NULL));
    assert(run(1,0,0,full));expect(0,1,full,"","");
    assert(run(1,0,0,""));expect(0,1,"","","");
    assert(run(1,0,0,"A"));
    assert(run(3,0,2,NULL));expect(0,5,"A","","A");
    assert(!run(3,0,2,NULL)); // destination occupied
    assert(store(2,50,"C") && settings_current().gain==50);expect(2,5,"A","","C");
    // Swapping keeps the same settings in play, including with an empty slot.
    assert(run(2,2,1,NULL));expect(1,3,"A","C","");assert(settings_current().gain==50);
    assert(run(2,0,1,NULL));expect(0,3,"C","A","");assert(settings_current().gain==50);
    assert(run(2,2,1,NULL));expect(0,5,"C","","A");
    assert(run(5,2,0,NULL));expect(2,5,"C","","A");assert(settings_current().gain==100);
    restart();expect(2,5,"C","","A");
    settings_read(status);assert(status[4]==0);
    // Clearing the active slot falls back to the first occupied one.
    assert(run(3,0,1,NULL) && run(4,2,0,NULL));expect(0,3,"C","C","");
    assert(run(4,0,0,NULL));expect(1,2,"","C","");assert(settings_current().gain==50);
    assert(!run(4,1,0,NULL));
    assert(run(2,0,2,NULL));expect(1,2,"","C",""); // both empty
    restart();expect(1,2,"","C","");
    assert(run(3,1,0,NULL) && run(4,0,0,NULL));expect(1,2,"","C",""); // inactive clear
    assert(run(3,1,0,NULL));expect(1,3,"C","C","");

    // Every rejected packet leaves all three pages and the bank unchanged.
    for(int op=1;op<=5;op++){
        bool pair=op==2||op==3;
        const char *name=op==1?"N":NULL;
        #define BAD(edit) do{request(b,op,1,pair?2:0,name);edit;assert(!send(b,60));}while(0)
        BAD(b[0]=0);BAD(b[0]=2);BAD(b[2]=3);BAD(b[2]=255);BAD(b[3]=3);BAD(b[4]=1);BAD(b[5]=1);
        BAD(put_revision(b,settings_version()-1));BAD(put_revision(b,settings_version()+1));
        BAD(b[3]=1); // same slot for a pair, nonzero destination otherwise
        for(int i=op==1?26:10;i<60;i++)BAD(b[i]=1);
        request(b,op,1,pair?2:0,name);
        uint8_t large[61]={0};memcpy(large,b,60);
        assert(!send(b,0) && !send(b,59) && !send(large,61));
    }
    assert(!run(0,1,0,NULL) && !run(6,1,0,NULL) && !run(255,1,0,NULL));
    const char *bad[]={"\n","\x7f","\xc2\x80","\xc2\x9f","\x80","\xc0\x80","\xc1\xbf","\xe0\x9f\xbf","\xed\xa0\x80","\xf0\x8f\xbf\xbf",
        "\xf4\x90\x80\x80","\xf5\x80\x80\x80","\xff","\xc3","\xc3" "A","\xe2\x82","123456789012345\xc3","12345678901234\xe2\x82"};
    for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!run(1,1,0,bad[i]) && !store(1,50,bad[i]));
    request(b,1,1,0,"N");b[12]='x';assert(!send(b,60)); // text after NUL
    const char *good[]={"\xc2\xa0","\xdf\xbf","\xe0\xa0\x80","\xed\x9f\xbf","\xee\x80\x80","\xf0\x90\x80\x80","\xf4\x8f\xbf\xbf"};
    for(unsigned i=0;i<sizeof(good)/sizeof(*good);i++){assert(run(1,1,0,good[i]));expect(1,3,"C",good[i],"");}

    // DA label framing. An older write without one drops the old name.
    assert(store(1,60,full));expect(1,3,"C",full,"");
    assert(store(1,60,""));expect(1,3,"C","","");
    assert(store(1,60,"X") && store(1,61,NULL));expect(1,3,"C","","");
    for(int i=0;i<4;i++){
        uint32_t v=settings_version();
        stage(1,62,i==3?NULL:"X",a,b);
        if(i==0)a[42]=2;
        if(i==1)a[42]=0;
        if(i==2)a[59]=1;
        if(i==3)b[48]=1; // DB never carries a label
        settings_write(0xda,a,60);settings_write(0xdb,b,60);
        assert(settings_version()==v);
    }
    assert(run(1,1,0,"X"));
    profile_t p=settings_current();
    settings_set((uint8_t*)&p,32);expect(1,3,"C","",""); // D3
    // Success discards a staged DA even if the client then restamps DB.
    stage(1,70,"S",a,b);settings_write(0xda,a,60);
    assert(run(1,1,0,"Y"));
    settings_write(0xdb,b,60);put_revision(b,settings_version());settings_write(0xdb,b,60);
    expect(1,3,"C","Y","");assert(settings_current().gain==61);
    // A replaced stage cannot leak its label into the next write.
    stage(1,61,"S",a,b);settings_write(0xda,a,60);assert(store(1,61,NULL));expect(1,3,"C","","");

    // Older v0.3 firmware edits slots1 only. Drop just the changed slot's name.
    assert(run(1,1,0,"Y"));restart();expect(1,3,"C","Y","");
    bank_t old;memcpy(&old,bytes,sizeof(old));
    old.slot=0;old.slots[1].base.gain=62;memcpy(bytes,&old,sizeof(old));
    settings_load();expect(0,3,"C","","");
    settings_read(status);assert(status[4]==0);
    // Returning to the named settings after a new save cannot revive the name.
    assert(run(1,0,0,"D"));restart();
    memcpy(&old,bytes,sizeof(old));old.slots[1].base.gain=61;memcpy(bytes,&old,sizeof(old));
    settings_load();expect(0,3,"D","","");

    // Label storage problems never affect settings.
    assert(store(1,63,"E"));names_fail=true;restart();names_fail=false;
    expect(1,3,"D","","");assert(settings_current().gain==63);
    assert(run(1,1,0,"E"));restart();expect(1,3,"D","E","");
    names[16]=0xff;settings_load();expect(1,3,"D","","");
    names_size=257;settings_load();expect(1,3,"","","");
    settings_read(status);assert(status[4]==0);
    int writes=profile_writes,labels_before=name_writes;
    settings_commit();assert(writes==profile_writes && labels_before==name_writes);
    profile_t untouched=DEFAULT_PROFILE;assert(!memcmp(&stored,&untouched,32));
    puts("PASS manager operations, every reserved byte, stale revisions and UTF-8 bounds");
    puts("PASS label transactions, persistence, downgrade edits and damaged records");
}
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
    test_manager();
    puts("PASS atomic slot writes, migration, corrupt bank, sparse cycling and restart");
    puts("PASS R2 selection survives disconnect");
    puts("PASS R1 Turbo capability, validation and disconnect persistence");
    puts("PASS legacy settings, live mode switch, padded writes, disconnect persistence and profile isolation");
}
C
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -Imain -Ilink "$d/delivery.c" -o "$d/delivery"
"$d/delivery"
