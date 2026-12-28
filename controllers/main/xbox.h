// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"

// Microsoft BLE IDs in Bluepad32's uni_controller_list.h. No Xbox radio,
// legacy Classic firmware or vendor-specific Elite paddle reports.
static inline bool xbox_model(unsigned vid,unsigned pid) {
    return vid==0x045e && (pid==0x0b13 || pid==0x0b20);
}

// BLE HID report reference supplies the ID separately. Layout cross-checked
// with asukiaaa/XboxControllerNotificationParser and Bluepad32.
static inline bool xbox_input(pad_t *out,unsigned id,const uint8_t *r,size_t n) {
    if (!r || id!=1 || (n!=15 && n!=16) || r[9]>3 || r[11]>3 || r[12]>8)
        return false;
    unsigned face=r[13], center=r[14];
    unsigned lt=r[8]+256u*r[9], rt=r[10]+256u*r[11];
    // Map 10-bit trigger pressure to USB bytes. Keep light touches digital.
    *out=(pad_t){
        .x=r[1], .y=r[3], .rx=r[5], .ry=r[7],
        .l2=lt>>2, .r2=rt>>2, .hat=r[12]?r[12]-1:8,
        .buttons=(face&3) | ((face&0x18)>>1) | ((face&0xc0)>>2) |
                 (!!lt<<6) | (!!rt<<7) | ((center&12)<<6) |
                 ((center&0x60)<<5) | ((center&16)<<8)
    };
    return true;
}
