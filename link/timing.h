// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>

// The RX FIFO holds at most 20 complete 49-byte reports in 1024 bytes.
// Use the next power of two to leave room for the consumer's current entry.
#define TIMING_SLOTS 32
typedef struct {
    uint32_t first_us, accepted_us;
    uint16_t slot_to_first_us;
    uint8_t first_type, fragments;
} radio_time_t;
typedef struct {
    uint32_t id;
    radio_time_t radio;
    uint32_t controls_us; // elapsed from first acceptance, zero unchanged, UINT32_MAX full fallback
} radio_sample_t;
extern uint32_t input_us[TIMING_SLOTS];
extern radio_time_t input_radio[TIMING_SLOTS];

extern radio_time_t pending_radio;
#ifdef ESP_PLATFORM
#include "esp_timer.h"
// Only the link task assembles ACL data. LLID 2 starts a new L2CAP
// packet. Continuations update its last accepted time. Ignore LMP.
static inline void stamp_acl(uint8_t llid,uint8_t type,uint32_t elapsed_us) {
    if (llid==2) {
        pending_radio=(radio_time_t){.first_us=(uint32_t)esp_timer_get_time(),
            .slot_to_first_us=elapsed_us,.first_type=type,.fragments=1};
        pending_radio.accepted_us=pending_radio.first_us;
    } else if (llid==1) {
        pending_radio.accepted_us=(uint32_t)esp_timer_get_time();
        pending_radio.fragments++;
    }
}
static inline void stamp_input(uint32_t id) {
    uint32_t now=(uint32_t)esp_timer_get_time();
    input_radio[id%TIMING_SLOTS]=pending_radio;
    __atomic_store_n(&input_us[id%TIMING_SLOTS],now,__ATOMIC_RELEASE);
}
#else
static inline void stamp_input(uint32_t id) { (void)id; }
#endif
