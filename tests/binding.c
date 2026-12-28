// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include "binding.h"
int main(void) {
    // Little-endian output of Studio's calibration_layout_and_corruption.
    const uint8_t bytes[] = {'D','S','3','B','I','N','D','1',1,1,1,1,1,1,119,0,
        252,1,247,1,255,1,111,0,116,0,115,0,0x73,0x1a,0x27,0xae};
    binding_t b;
    _Static_assert(sizeof(bytes)==sizeof(b) && offsetof(binding_t,crc)==28,"binding format");
    memcpy(&b,bytes,sizeof(b));
    const uint32_t crc=0xae271a73;
    assert(valid_binding(&b,crc) && b.trim==119 && b.scale[1]==503 && b.scale[4]==116);
    assert(!valid_binding(&b,crc^1));
    b.scale[3]=0; assert(!valid_binding(&b,crc));
    b.scale[3]=111; memset(b.peer,0,6); assert(!valid_binding(&b,crc));
    puts("PASS Studio binding layout, invalid checksum, scale and address");
}
