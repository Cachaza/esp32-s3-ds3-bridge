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
