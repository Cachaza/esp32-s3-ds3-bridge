#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct __attribute__((packed)) {
    uint8_t x,y,rx,ry,l2,r2,hat;
    uint16_t buttons;
} pad_t;
#define NEUTRAL ((pad_t){128,128,128,128,0,0,8,0})

static inline uint8_t pad_hat(unsigned bits) {
    // DS3 U/R/D/L bits. Opposite directions cancel to a neutral hat.
    static const uint8_t hat[16]={8,0,2,1,4,8,3,8,6,7,8,8,5,8,8,8};
    return hat[bits&15];
}

static inline bool map_ds3(pad_t *out,const uint8_t *r,size_t n) {
    if (n!=49 || r[0]!=1 || r[1]==0xff) return false;
    unsigned a=r[2], b=r[3];
    // Cross, circle, square, triangle, L1/R1, L2/R2, select, start, L3/R3, PS.
    uint16_t keys=((b>>6)&1)|((b>>4)&2)|((b>>5)&4)|((b>>1)&8)|
                  ((b&12)<<2)|((b&3)<<6)|((a&1)<<8)|((a&8)<<6)|
                  ((a&6)<<9)|((r[4]&1)<<12);
    *out=(pad_t){r[6],r[7],r[8],r[9],r[18],r[19],pad_hat(a>>4),keys};
    return true;
}
