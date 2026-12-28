// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "bt_br/bt_host.h"
#include "bt_br/bt_bb.h"
#include "scheduler.h"
#include "ds4.h"

// Each report has two DH1s. Generate one every 22.5 ms (measured DS3
// cadence), or every 10 ms to exercise four links at their ideal ceiling.
enum { NORMAL_FRAMES=22500/SCHED_FRAME_US, FAST_FRAMES=2*SCHED_LINKS,
       JOIN_FRAMES=100000/SCHED_FRAME_US, RUN_FRAMES=2000000/SCHED_FRAME_US };
typedef struct {
    struct bt_host host;
    unsigned address, seq, last, frame, start, due, period, first, final;
    bool ack, sent, enabled, led, have_last, reply_only;
    unsigned tx, rx, dup, bad, retries, generated, reports, missed, invalid;
    unsigned age_sum,age_max;
    ds4_t pad;
} air_link;

void air_init(air_link *l,unsigned address,bool emulator,unsigned period);
void air_generate(air_link *l,unsigned frame);
const struct bt_acl *air_head(air_link *l,struct bt_header *h,bool emulator);
void air_accept(air_link *l,bool emulator,struct bt_header h,bool valid,
                uint8_t llid,const uint8_t *data,size_t size);
