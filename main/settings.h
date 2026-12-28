// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "profile.h"
void settings_load(void);
void settings_delivery(const uint8_t *buf,size_t n);
void settings_commit(void);
profile_t settings_current(void);
uint32_t settings_version(void);
void settings_set(const uint8_t *buf,size_t n);
void settings_sample(bool live,uint8_t battery,bool calibrated,pad_t raw,pad_t out,int16_t yaw,uint32_t count,bool turbo_active,uint8_t hz);
void settings_read(uint8_t *buf);

// byte-only fields keep the feature report identical across host and ESP.
typedef struct {
    uint8_t toggles[2], shift, layer[16], stage[2], action[2], reset[2];
    uint8_t center[4], low[4], high[4], notify;
} extra_t;
typedef struct { profile_t base; extra_t extra; } preset_t;
_Static_assert(sizeof(extra_t)==38 && sizeof(preset_t)==70, "Studio slot wire layout");
#define DEFAULT_EXTRA ((extra_t){.shift=16,.layer={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}, \
    .center={128,128,128,128},.high={255,255,255,255}})
preset_t settings_preset(void);
bool settings_cycle(int direction);
uint8_t settings_slot(void);
bool settings_multiple(void);
void settings_indicators(uint16_t latched, bool shifted);
enum { PRESET_BASE=0xda, PRESET_EXTRA=0xdb, PRESET_MANAGE=0xdc, PRESET_BYTES=60, PRESET_SLOTS=3, LABEL_BYTES=16 };
enum { MANAGE_RENAME=1, MANAGE_SWAP, MANAGE_COPY, MANAGE_CLEAR, MANAGE_ACTIVATE };
void settings_page(uint8_t id,uint8_t *buf);
void settings_write(uint8_t id,const uint8_t *buf,size_t n);
void settings_manage(const uint8_t *buf,size_t n);
