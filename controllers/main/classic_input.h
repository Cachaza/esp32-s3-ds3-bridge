// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "pad.h"

// The Classic component's channel argument carries this selector instead
// of an RFCOMM channel. The actual HID PSMs are fixed by the HID profile.
enum pad_model { MODEL_DS4=1, MODEL_DS5, MODEL_PRO };

// Sony's extended Bluetooth reports include CRC32 over HIDP 0xa1 and
// the report bytes, excluding the final little-endian checksum.
static inline bool sony_crc(const uint8_t *p) {
    uint32_t crc=0xffffffff;
    for (unsigned i=0;i<75;i++) {
        crc^=i?p[i-1]:0xa1;
        for (int bit=0;bit<8;bit++) crc=(crc>>1)^(crc&1?0xedb88320u:0);
    }
    crc=~crc;
    for (unsigned i=0;i<4;i++) if (p[74+i]!=(uint8_t)(crc>>(8*i))) return false;
    return true;
}

// Button positions, not printed letters. Bluepad32 uni_hid_parser_switch,
// uni_hid_parser_ds4 and SDL_hidapi_ps5 document the input layouts.
static inline bool classic_input(pad_t *out,unsigned model,const uint8_t *p,size_t n) {
    if (!p || !n) return false;
    pad_t v=NEUTRAL;
    if (model==MODEL_PRO) {
        if (p[0]==0x3f && n==12) {
            v.buttons=p[1]|((p[2]&31)<<8);
            v.hat=p[3];
            v.x=p[5]; v.y=p[7]; v.rx=p[9]; v.ry=p[11];
        } else if (p[0]==0x30 && n==49) {
            unsigned r=p[3], c=p[4], l=p[5];
            v.buttons=((r&12)>>2)|((r&3)<<2)|((l&64)>>2)|((r&64)>>1)|
                ((l&128)>>1)|(r&128)|((c&3)<<8)|((c&8)<<7)|((c&4)<<9)|((c&16)<<8);
            v.hat=pad_hat(((l&2)>>1)|((l&4)>>1)|((l&1)<<2)|(l&8));
            // Nominal 12-bit stick range. Calibration is not read yet.
            v.x=(p[6]>>4)|(p[7]<<4); v.y=255-p[8];
            v.rx=(p[9]>>4)|(p[10]<<4); v.ry=255-p[11];
        } else return false;
        v.l2=(v.buttons&64)?255:0;
        v.r2=(v.buttons&128)?255:0;
    } else if (model==MODEL_DS4 || model==MODEL_DS5) {
        const uint8_t *axis, *keys, *triggers;
        if (p[0]==1 && (n==10 || (model==MODEL_DS5 && n==78))) {
            axis=p+1; keys=axis+4; triggers=axis+7;
        } else if (model==MODEL_DS4 && p[0]==0x11 && n==78 && sony_crc(p)) {
            axis=p+3; keys=axis+4; triggers=axis+7;
        } else if (model==MODEL_DS5 && p[0]==0x31 && n==78 && sony_crc(p)) {
            axis=p+2; keys=axis+7; triggers=axis+4;
        } else return false;
        v.x=axis[0]; v.y=axis[1]; v.rx=axis[2]; v.ry=axis[3];
        v.l2=triggers[0]; v.r2=triggers[1]; v.hat=keys[0]&15;
        v.buttons=((keys[0]&0x60)>>5)|((keys[0]&16)>>2)|((keys[0]&128)>>4)|
                  (keys[1]<<4)|((keys[2]&1)<<12);
    } else return false;
    if (v.hat>8) return false;
    *out=v;
    return true;
}
