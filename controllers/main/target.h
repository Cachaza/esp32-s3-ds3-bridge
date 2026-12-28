// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <string.h>
#include "classic_input.h"

// Fixed-width command from the board's local serial console. No device discovery.
static inline int digit(char c) {
    if (c>='0' && c<='9') return c-'0';
    if (c>='A' && c<='F') return c-'A'+10;
    if (c>='a' && c<='f') return c-'a'+10;
    return -1;
}

static inline unsigned parse_target(const char *line,size_t n,uint8_t addr[6]) {
    if (n!=sizeof("ds4 00:00:00:00:00:00")-1 || line[3]!=' ') return 0;
    unsigned model=!memcmp(line,"ds4",3)?MODEL_DS4:!memcmp(line,"ds5",3)?MODEL_DS5:
                   !memcmp(line,"pro",3)?MODEL_PRO:0;
    unsigned any=0,all=255;
    for (unsigned i=0;i<6;i++) {
        const char *b=line+4+i*3;
        int hi=digit(b[0]),lo=digit(b[1]);
        if (hi<0 || lo<0 || (i<5 && b[2]!=':')) return 0;
        addr[i]=(hi<<4)|lo;
        any|=addr[i]; all&=addr[i];
    }
    return any && all!=255?model:0;
}
