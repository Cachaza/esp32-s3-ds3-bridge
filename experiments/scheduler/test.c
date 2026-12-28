// SPDX-License-Identifier: AGPL-3.0-or-later
// Deterministic host checks of the scheduler's guarantees.
#include "scheduler.h"
#include <stdio.h>
#include <stdlib.h>

// Unlike assert, also active with NDEBUG.
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)

static uint32_t seed = 1;
static uint32_t rnd(void) // xorshift32, same sequence on every host
{
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}

static void open_links(sched_t *s, unsigned n, uint32_t frame)
{
    sched_init(s);
    for (unsigned i = 0; i < n; i++) CHECK(sched_connect(s, i, frame));
}

static void rotation(void)
{
    // Every link count, across a wrap of the frame number.
    for (unsigned n = 1; n <= SCHED_LINKS; n++) {
        sched_t s;
        uint32_t f = UINT32_MAX - 500;
        open_links(&s, n, f);
        for (unsigned i = 0; i < 1200; i++, f++) {
            const int want = n > 1 ? (int)(i % n) : i % 2 ? SCHED_NONE : 0;
            CHECK(sched_next(&s, f) == want);
            sched_report(&s, SCHED_HEARD);
        }
    }
    puts("PASS strict rotation for 1 to 4 links, every other frame for one, frame wrap");
}

static void arguments(void)
{
    sched_t s;
    sched_init(&s);
    CHECK(sched_next(&s, 0) == SCHED_NONE);
    CHECK(sched_report(&s, SCHED_SILENT) == SCHED_NONE);
    CHECK(!sched_connect(&s, SCHED_LINKS, 0) && !sched_disconnect(&s, SCHED_LINKS));
    CHECK(!sched_disconnect(&s, 0));
    CHECK(sched_connect(&s, 0, 0) && !sched_connect(&s, 0, 0));
    // A link replaced during its own exchange must not inherit the outcome.
    CHECK(sched_next(&s, 0) == 0);
    CHECK(sched_disconnect(&s, 0) && sched_connect(&s, 0, 1));
    CHECK(sched_report(&s, SCHED_LATE) == SCHED_NONE && !s.retry);
    CHECK(sched_next(&s, 1) == 0);
    puts("PASS empty table, bad indices, replacement during an exchange");
}

static void late(void)
{
    // One late frame moves everyone by one frame and keeps the order.
    sched_t s;
    open_links(&s, 4, 0);
    CHECK(sched_next(&s, 0) == 0); sched_report(&s, SCHED_LATE);
    for (int i = 0; i < 8; i++) { CHECK(sched_next(&s, i + 1) == i % 4); sched_report(&s, SCHED_HEARD); }
    // A link that is always late uses two frames per rotation, no more.
    open_links(&s, 4, 0);
    static const int order[] = { 0, 0, 1, 2, 3 };
    for (int i = 0; i < 1000; i++) {
        const int link = sched_next(&s, i);
        CHECK(link == order[i % 5]);
        sched_report(&s, link ? SCHED_HEARD : SCHED_LATE);
    }
    // The retry belongs to the old connection, not to a new one at its index.
    open_links(&s, 4, 0);
    CHECK(sched_next(&s, 0) == 0); sched_report(&s, SCHED_LATE);
    CHECK(sched_disconnect(&s, 0) && sched_connect(&s, 0, 1) && sched_next(&s, 1) == 1);
    puts("PASS late transmission retried once, permanent lateness bounded");
}

static void timeout(void)
{
    // A silent link is removed after the timeout and before one more rotation.
    for (unsigned n = 1; n <= SCHED_LINKS; n++) for (int late = 0; late < 2; late++) {
        sched_t s;
        open_links(&s, n, 0);
        uint32_t f = 0;
        int lost = SCHED_NONE;
        for (; lost == SCHED_NONE; f++) {
            CHECK(f < SCHED_TIMEOUT_FRAMES + SCHED_LINKS + 2);
            const int link = sched_next(&s, f);
            lost = sched_report(&s, link ? SCHED_HEARD : late ? SCHED_LATE : SCHED_SILENT);
        }
        CHECK(lost == 0 && f > SCHED_TIMEOUT_FRAMES);
        for (unsigned i = 0; i < 100; i++) CHECK(sched_next(&s, f++) != 0);
        CHECK(sched_connect(&s, 0, f));
    }
    // One valid header restarts it.
    sched_t s;
    open_links(&s, 1, 0);
    for (uint32_t f = 0; f < 5*SCHED_TIMEOUT_FRAMES; f++) {
        sched_next(&s, f);
        CHECK(sched_report(&s, f % 1000 ? SCHED_SILENT : SCHED_HEARD) == SCHED_NONE);
    }
    puts("PASS silent and always-late links time out, one header restarts the timer");
}

static void churn(void)
{
    // Whatever the links and the radio do, a connected link's turn comes after at most
    // one frame for each other link, plus the frames nobody could use.
    sched_t s;
    sched_init(&s);
    uint32_t turn[SCHED_LINKS] = { 0 }, idle = 0, idle_at[SCHED_LINKS] = { 0 }, worst = 0;
    unsigned grants = 0;
    for (uint32_t f = 0; f < 2000000; f++) {
        const uint32_t r = rnd();
        if (r % 16 == 0) {
            const unsigned link = r >> 8 & 3;
            if (s.active[link]) sched_disconnect(&s, link);
            else { sched_connect(&s, link, f); turn[link] = f; idle_at[link] = idle; }
        }
        if ((r >> 12) % 32 == 0) { idle++; continue; } // frame taken for something else
        const int link = sched_next(&s, f);
        if (link == SCHED_NONE) {
            // Only for a lone link or one just polled. Never two frames in a row.
            for (unsigned i = 0; i < SCHED_LINKS; i++) CHECK(!s.active[i] || f - s.sent[i] == 1);
            idle++;
            continue;
        }
        CHECK(s.active[link]);
        grants++;
        const bool is_late = (rnd() & 31) == 0;
        const uint32_t wait = f - turn[link] - (idle - idle_at[link]);
        if (wait > worst) worst = wait;
        if (is_late) idle++; // charged like a skipped frame
        turn[link] = f; idle_at[link] = idle - is_late;
        sched_report(&s, is_late ? SCHED_LATE : rnd() & 1 ? SCHED_HEARD : SCHED_SILENT);
    }
    CHECK(worst <= SCHED_LINKS);
    printf("PASS churn, %u grants, longest wait for a turn %u frames excluding unusable ones\n", grants, worst);
}

int main(void)
{
    rotation(); arguments(); late(); timeout(); churn();
}
