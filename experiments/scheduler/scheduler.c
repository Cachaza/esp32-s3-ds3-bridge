// SPDX-License-Identifier: AGPL-3.0-or-later
#include "scheduler.h"
#include <string.h>

void sched_init(sched_t *s)
{
    memset(s, 0, sizeof(*s));
    s->granted = SCHED_NONE;
    s->last = SCHED_LINKS - 1; // start with link 0
}

bool sched_connect(sched_t *s, unsigned link, uint32_t frame)
{
    if (link >= SCHED_LINKS || s->active[link]) return false;
    s->active[link] = true;
    s->heard[link] = frame;
    s->sent[link] = frame - SCHED_REVISIT_FRAMES; // eligible at once
    return true;
}

bool sched_disconnect(sched_t *s, unsigned link)
{
    if (link >= SCHED_LINKS || !s->active[link]) return false;
    s->active[link] = false;
    if (s->granted == (int)link) s->granted = SCHED_NONE;
    if (s->last == (int)link) s->retry = false;
    return true;
}

int sched_next(sched_t *s, uint32_t frame)
{
    const int start = s->last + !s->retry;
    s->retrying = s->retry;
    s->retry = false;
    s->granted = SCHED_NONE;
    for (int i = 0; i < SCHED_LINKS; i++) {
        const int link = (start + i) % SCHED_LINKS;
        if (!s->active[link] || frame - s->sent[link] < SCHED_REVISIT_FRAMES) continue;
        s->previous_sent = s->sent[link];
        s->sent[link] = s->frame = frame;
        return s->granted = s->last = link;
    }
    return SCHED_NONE;
}

int sched_report(sched_t *s, sched_result_t result)
{
    const int link = s->granted;
    if (link == SCHED_NONE) return SCHED_NONE;
    s->granted = SCHED_NONE;
    if (result == SCHED_HEARD) {
        s->heard[link] = s->frame;
        return SCHED_NONE;
    }
    if (result == SCHED_LATE) {
        // The packet for this link is already staged. Trying it again costs
        // every link one frame. Skipping it would cost this one a rotation.
        // Only once, so that a link that is always late cannot block others.
        s->sent[link] = s->previous_sent;
        s->retry = !s->retrying;
    }
    if (s->frame - s->heard[link] < SCHED_TIMEOUT_FRAMES) return SCHED_NONE;
    sched_disconnect(s, link);
    return link;
}
