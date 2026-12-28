// SPDX-License-Identifier: AGPL-3.0-or-later
// Round-robin polling of up to four one-slot ACL links by a piconet central.
// No clock, allocation, locking or radio access. One task owns the state.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SCHED_LINKS 4
#define SCHED_NONE (-1)

// A frame is one central slot and the peripheral's reply slot. Bluetooth
// defines the 625 us slot. DH1, DM1, POLL and NULL each fit in one.
#define SCHED_SLOT_US 625
#define SCHED_FRAME_US (2 * SCHED_SLOT_US)

// 2.5 s without a valid header, the driver's IDLE_FRAMES (RESEARCH.md, Bench limits).
#define SCHED_TIMEOUT_FRAMES 2000

// Leave a frame between two packets to the same link. The reply is rendered
// during the previous capture. When that capture is another link's, the
// acknowledgement to put in the reply is already known. A lone link polled
// back to back would have to predict it and lose a frame when wrong.
// Never delays a rotation of two or more links.
#define SCHED_REVISIT_FRAMES 2

typedef enum {
    SCHED_HEARD,  // valid header, whatever its type or payload CRC
    SCHED_SILENT, // sent, no valid header came back
    SCHED_LATE,   // missed our own transmit deadline, nothing was sent
} sched_result_t;

typedef struct {
    uint32_t sent[SCHED_LINKS], heard[SCHED_LINKS]; // frame numbers
    uint32_t frame, previous_sent;                  // the current grant
    int8_t granted, last;                           // links
    bool retry, retrying;                           // the last link goes again
    bool active[SCHED_LINKS];
} sched_t;

void sched_init(sched_t *s);

// Add a link that has finished connecting, or remove one. False if the index
// is out of range or the link is already in that state. Never touches the
// turns of the other links.
bool sched_connect(sched_t *s, unsigned link, uint32_t frame);
bool sched_disconnect(sched_t *s, unsigned link);

// The link to poll in this frame or SCHED_NONE. Call at most once per frame.
// Frames may be skipped, for example for page scan: nobody loses a turn,
// everyone waits that much longer. Frame numbers may wrap.
int sched_next(sched_t *s, uint32_t frame);

// Outcome of the last grant, before the next call to sched_next. An
// unreported grant counts as a used turn. Returns the link if it just timed
// out and was removed, else SCHED_NONE.
int sched_report(sched_t *s, sched_result_t result);
