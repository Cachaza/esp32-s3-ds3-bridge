#pragma once
#include <stdint.h>
enum { SCANS, IDS, FHS_OK, PEERS, LMP_LAST, LMP_SETUP, CONTROL, INTERRUPT, ENABLE,
       HANDSHAKE, INPUTS, INVALID, RX, TX, CRC, LATE, MAPPED, TEMP10, USB_OUT, MOTOR_WRITES, MOTOR_VALUE, MOTOR_TX, MOTOR_ON, MOTOR_ACK,
       MOTION_X, MOTION_Y, MOTION_Z, MOTION_YAW, MOTOR_PENDING, LED_READY,
       EARLY_PACKETS, DEFERRED_PACKETS, MAX_DISPATCH, MIN_LEAD, COMPLETE_ONLY, TRACE_COUNT };
// Low 16 bits of the coalesced DS3 output carry both motor values.
enum { OUTPUT_VALID=1u<<16, OUTPUT_TURBO=1u<<17, OUTPUT_RATE_SHIFT=18 };
extern uint32_t trace[TRACE_COUNT];
#define COUNT(i) __atomic_add_fetch(&trace[i],1,__ATOMIC_RELAXED)
#define SET(i,v) __atomic_store_n(&trace[i],(v),__ATOMIC_RELAXED)
#define GET(i) __atomic_load_n(&trace[i],__ATOMIC_RELAXED)
