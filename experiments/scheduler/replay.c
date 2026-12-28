// SPDX-License-Identifier: AGPL-3.0-or-later
// Feeds report times recorded on one DS3 to the scheduler as 1 to 4 pads.
// The recording is measured. Every multi-pad figure printed here is modeled.
// See README.md for what the model assumes.
#include "scheduler.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROWS 1024
#define PHASE_US 125          // sweep step for the pad's clock against ours, 10 per frame
#define PERIOD_US 22500       // measured median, joins the end of the trace to its start
#define SEED 0x5eed

static void fail(const char *why) { printf("FAIL %s\n", why); exit(1); }

typedef struct {
    int64_t head, tail;       // start of the slots that carried the two fragments, from row 0
    int controls, whole;      // reply slot start to USB completion. controls is 0 if nothing changed
} report_t;
static report_t trace[ROWS];

// ---- statistics, nearest rank as in RESEARCH.md
typedef struct { int *v; size_t n, room; } list_t;
static void add(list_t *l, int64_t x)
{
    if (l->n == l->room) {
        l->room = l->room ? 2*l->room : 4096;
        if (!(l->v = realloc(l->v, l->room*sizeof(*l->v)))) fail("out of memory");
    }
    l->v[l->n++] = (int)x;
}
static int order(const void *a, const void *b) { return (*(const int *)a > *(const int *)b) - (*(const int *)a < *(const int *)b); }
static int rank(const list_t *l, unsigned percent) { return l->n ? l->v[(l->n*percent + 99)/100 - 1] : 0; }
static void show(const char *name, list_t *l)
{
    qsort(l->v, l->n, sizeof(*l->v), order);
    printf("  %-34s %6.3f %6.3f %6.3f %6.3f  n %zu\n", name,
           rank(l, 50)/1e3, rank(l, 95)/1e3, rank(l, 99)/1e3, rank(l, 100)/1e3, l->n);
    l->n = 0;
}

// ---- recording
static void load(const char *path)
{
    static const char header[] = "id,received_us,submitted_us,completed_us,queue_us,usb_us,total_us,"
        "first_acl_us,last_acl_us,slot_to_first_us,first_type,fragments,fragmentation_us,deferred_us,"
        "accepted_to_usb_us,slot_to_usb_us,first_to_controls_us,slot_to_controls_us,full_fallback";
    FILE *f = fopen(path, "r");
    char line[512];
    if (!f || !fgets(line, sizeof(line), f)) fail("cannot read the recording");
    line[strcspn(line, "\r\n")] = 0;
    if (strcmp(line, header)) fail("unexpected CSV columns");
    uint32_t previous = 0, id = 0;
    int64_t t = 0;
    int n = 0;
    list_t controls = { 0 }, whole = { 0 };
    for (; fgets(line, sizeof(line), f); n++) {
        if (n == ROWS) fail("more rows than expected");
        uint32_t v[19];
        char *p = line;
        for (int i = 0; i < 19; i++) {
            char *end;
            v[i] = strtoul(p, &end, 10);
            if (end == p || (i < 18 && *end != ',')) fail("bad CSV row");
            p = end + 1;
        }
        if (v[10] != 4 || v[11] != 2 || v[18]) fail("expected two DH1 fragments and no fallback");
        if (n && v[0] != id + 1) fail("gap in report IDs");
        const uint32_t slot = v[7] - v[9];
        if (n) t += (uint32_t)(slot - previous); // the board's timer may wrap
        previous = slot;
        id = v[0];
        // The slot offset is only recorded for the first fragment. Use it for both.
        trace[n] = (report_t){ .head = t, .tail = t + v[12], .controls = v[17], .whole = v[9] + v[14] };
        if (v[17]) add(&controls, v[17]);
        add(&whole, v[15]);
    }
    fclose(f);
    if (n != ROWS) fail("fewer rows than expected");
    puts("MEASURED, one pad as central (columns: p50 p95 p99 max, ms)");
    show("first slot to changed controls", &controls);
    show("first slot to complete report", &whole);
    free(controls.v); free(whole.v);
}

// ---- model
typedef struct {
    const char *name;
    int links, prepare_us;    // a fragment must be ready this long before the reply slot
    bool queued;              // tail ready together with the head, not when it was recorded
    int loss_ppm;             // exchanges lost either way
    uint32_t every, gap;      // frames reserved for something else
    uint32_t vanish;          // link 0 goes silent at this frame
} scenario_t;

static uint32_t seed;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }

static void replay(const scenario_t *c)
{
    static list_t wait, controls, whole, interval, during, after;
    long polls = 0, empty = 0, frames = 0;
    int deepest = 0;
    long lost_at = 0;
    list_t each[SCHED_LINKS] = { 0 };
    const int64_t span = trace[ROWS - 1].head + PERIOD_US;
    const int phases = c->links*SCHED_FRAME_US/PHASE_US;
    seed = SEED;
    for (int phase = 0; phase < phases; phase++) {
        sched_t s;
        sched_init(&s);
        int row[SCHED_LINKS] = { 0 }, part[SCHED_LINKS] = { 0 };
        int64_t base[SCHED_LINKS], done[SCHED_LINKS] = { 0 };
        for (int l = 0; l < c->links; l++) {
            sched_connect(&s, l, 0);
            base[l] = phase*PHASE_US - trace[l*(ROWS/SCHED_LINKS)].head;
        }
        uint32_t lost = 0;
        // All pads have a full trace. Stop when the shortest one ends.
        for (uint32_t f = 0; ; f++) {
            bool finished = false;
            for (int l = 0; l < c->links; l++) finished |= row[l] == ROWS;
            if (finished) break;
            // Twice the recording is far beyond any loss modeled here.
            if ((int64_t)f*SCHED_FRAME_US > 2*span) fail("a pad is starved");
            frames++;
            if (c->every && f % c->every < c->gap) continue;
            const int l = sched_next(&s, f);
            if (l == SCHED_NONE) continue;
            polls++;
            const bool gone = c->vanish && !l && f >= c->vanish;
            if (gone || (c->loss_ppm && rnd() % 1000000 < (uint32_t)c->loss_ppm)) {
                if (sched_report(&s, SCHED_SILENT) != SCHED_NONE) {
                    if (!gone) fail("a live link timed out");
                    lost = f;
                    lost_at = f - c->vanish;
                }
                continue;
            }
            sched_report(&s, SCHED_HEARD);
            const int64_t reply = (int64_t)f*SCHED_FRAME_US + SCHED_SLOT_US;
            const int at = l*(ROWS/SCHED_LINKS) + row[l];
            const report_t *r = &trace[at % ROWS];
            const int64_t start = base[l] + (at >= ROWS ? span : 0);
            const int64_t head = start + r->head;
            const int64_t ready = part[l] && !c->queued ? start + r->tail : head;
            if (ready + c->prepare_us > reply) { empty++; continue; }
            if (!part[l]) {
                // Reports waiting in the pad, this one included.
                int depth = 0;
                for (int i = at; i < at + 8 && row[l] + i - at < ROWS; i++)
                    depth += base[l] + (i >= ROWS ? span : 0) + trace[i % ROWS].head <= reply;
                if (depth > deepest) deepest = depth;
                const int w = (int)(reply - head);
                if (c->vanish && l) {
                    if (lost) add(&after, w); else if (f >= c->vanish) add(&during, w);
                }
                add(&wait, w);
                add(&each[l], w);
                if (r->controls) add(&controls, w + r->controls);
                part[l] = 1;
            } else {
                add(&whole, reply - head + r->whole);
                if (done[l]) add(&interval, reply - done[l]);
                done[l] = reply;
                part[l] = 0;
                row[l]++;
            }
        }
    }
    printf("\nMODELED, %s\n", c->name);
    show("added wait for a reply slot", &wait);
    show("ready to changed controls", &controls);
    show("ready to complete report", &whole);
    show("between complete reports", &interval);
    if (c->vanish) {
        printf("  pad 0 removed %ld frames (%.3f s) after going silent\n", lost_at, lost_at*SCHED_FRAME_US/1e6);
        show("others' wait while it is silent", &during);
        show("others' wait after removal", &after);
    }
    printf("  longest wait per pad");
    for (int l = 0; l < c->links; l++) {
        qsort(each[l].v, each[l].n, sizeof(int), order);
        printf(" %.3f", rank(&each[l], 100)/1e3);
        // The promise the scheduler makes when no exchange is lost.
        const int64_t bound = c->prepare_us + (int64_t)((c->links == 1 ? 2 : c->links) + c->gap)*SCHED_FRAME_US;
        if (!c->loss_ppm && rank(&each[l], 100) > bound) fail("wait above the bound");
        free(each[l].v);
    }
    printf(" ms\n  %ld polls per pad per second, %.0f%% carried no input, at most %d report(s) waiting\n",
           (long)(polls*1e6/SCHED_FRAME_US/frames/c->links), 100.*empty/polls, deepest);
}

int main(int argc, char **argv)
{
    if (argc != 2) { printf("usage: %s slot-final.csv\n", argv[0]); return 2; }
    load(argv[1]);
    // 79 rejected packets of 17988 received in the same recording. Headers
    // that never arrived were not recorded, so this is a floor.
    enum { MEASURED = 4392, SLOT = SCHED_SLOT_US };
    static const scenario_t list[] = {
        { "1 pad", 1, SLOT, false, 0, 0, 0, 0 },
        { "2 pads", 2, SLOT, false, 0, 0, 0, 0 },
        { "4 pads", 4, SLOT, false, 0, 0, 0, 0 },
        { "4 pads, reply loaded instantly", 4, 0, false, 0, 0, 0, 0 },
        { "4 pads, reply loaded two slots ahead", 4, 2*SLOT, false, 0, 0, 0, 0 },
        { "2 pads, second fragment queued with the first", 2, SLOT, true, 0, 0, 0, 0 },
        { "4 pads, second fragment queued with the first", 4, SLOT, true, 0, 0, 0, 0 },
        { "2 pads, 0.44% of exchanges lost", 2, SLOT, false, MEASURED, 0, 0, 0 },
        { "4 pads, 0.44% of exchanges lost", 4, SLOT, false, MEASURED, 0, 0, 0 },
        { "2 pads, 10% of exchanges lost", 2, SLOT, false, 100000, 0, 0, 0 },
        { "4 pads, 10% of exchanges lost", 4, SLOT, false, 100000, 0, 0, 0 },
        // 11.25 ms of page scan every 1.28 s, so that another pad can connect.
        { "4 pads, 9 frames of page scan every 1024", 4, SLOT, false, 0, 1024, 9, 0 },
        { "2 pads, pad 0 goes silent after 5 s", 2, SLOT, false, 0, 0, 0, 4000 },
        { "4 pads, pad 0 goes silent after 5 s", 4, SLOT, false, 0, 0, 0, 4000 },
    };
    for (size_t i = 0; i < sizeof(list)/sizeof(*list); i++) replay(&list[i]);
}
