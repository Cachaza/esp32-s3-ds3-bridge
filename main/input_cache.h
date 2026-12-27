// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string.h>
#include "pad.h"
#include "motion.h"

typedef struct {
    uint32_t id;
    pad_t pad;
    motion_t motion;
} input_cache_t;

// The host polls every millisecond. Leave the endpoint available between
// wireless samples, even if buttons are held. Always submit new samples,
// software changes (including the loss-of-link neutral) and USB-only tests.
static inline bool input_pending(const input_cache_t *last, uint32_t id,
                                 pad_t pad, const motion_t *motion) {
    return !id || id!=last->id || memcmp(&pad,&last->pad,sizeof(pad)) ||
           memcmp(motion,&last->motion,sizeof(*motion));
}

// If a full sample and a newer control prefix drain together, send the
// newest controls with the pending motion. A failed full transfer must
// also be retried without waiting for another continuation.
static inline bool controls_only(const uint32_t *prefix,uint32_t id,uint32_t completed) {
    return prefix && id==completed;
}
