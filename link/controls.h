// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string.h>

// DH1 holds 27 payload bytes. Subtract the L2CAP header and HIDP tag.
// Report bytes 0..21 include both analog triggers (18,19). Only the
// internal FIFO uses this tag. A wire report must still have ID 1.
enum { DS3_BYTES=49, CONTROL_BYTES=27-4-1, CONTROL_TAG=0xfe };
_Static_assert(CONTROL_BYTES>=20 && CONTROL_BYTES+sizeof(uint32_t)<=DS3_BYTES,
               "DS3 controls and timing must fit the FIFO entry");

static inline void pack_controls(uint8_t entry[DS3_BYTES],const uint8_t *report,uint32_t first_us) {
    memcpy(entry,report,CONTROL_BYTES);
    entry[0]=CONTROL_TAG;
    memcpy(entry+CONTROL_BYTES,&first_us,sizeof(first_us));
}

static inline uint32_t unpack_controls(uint8_t entry[DS3_BYTES]) {
    uint32_t first_us;
    memcpy(&first_us,entry+CONTROL_BYTES,sizeof(first_us));
    entry[0]=1;
    return first_us;
}
