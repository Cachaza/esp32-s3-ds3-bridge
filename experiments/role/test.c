// SPDX-License-Identifier: AGPL-3.0-or-later
#include <assert.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "radio.h"
#include "role.h"
#include "timing.h"
#include "spp_ring.h"
#include "spp_packet.h"
#include "bt_br/bt_gfsk.h"
#include "bt_br/bt_rx.h"
static void stamp_acl(uint8_t llid,uint8_t type,uint32_t elapsed) {}

uint32_t trace[TRACE_COUNT];
radio_time_t pending_radio;
uint64_t radio_slept;
static void vTaskDelay(int ticks) { assert(0); }
#include "loop.h"

static const struct bt_fhs old={.lap=0x8bc40d,.nap=0xabcd,.uap=0x54,.lt_addr=3};
static const struct bt_fhs local={.lap=0x345678,.uap=0x12,.nap=0xbeef,.lt_addr=1};
static const uint8_t host_request[]={51<<1};
static const uint8_t accepted[]={7,19}, refused[]={9,19,0x21};
static const uint8_t features[]={39<<1,0x28,4,0,0,0,0,0,0};
static const uint8_t offset[]={105,0x38,1,0x78,0x56,0x34,0x12,0xef,0xbe};

static void negotiation(void) {
    struct bt_host h={0};
    assert(role_retry_as_peripheral(ROLE_ABORT,0,0));
    assert(role_retry_as_peripheral(ROLE_FALLBACK,0,3));
    assert(role_retry_as_peripheral(ROLE_CENTRAL,0,0));
    assert(!role_retry_as_peripheral(ROLE_CENTRAL,1,0));
    assert(!role_retry_as_peripheral(ROLE_NEW,0,0));
    struct role_trial r={0};
    uint32_t wrap=ROLE_CLOCK_MASK-3;
    assert(role_lmp(&r,&h,&local,wrap,host_request,1));
    assert(r.phase==ROLE_QUERY && h.count==1 && h.queue[0].data[0]==79);
    bt_host_ack(&h);
    uint8_t reply[9]={81,0x28};
    assert(role_lmp(&r,&h,&local,wrap,reply,8) && !h.count);
    assert(role_lmp(&r,&h,&local,wrap,reply,9));
    assert(h.count==2 && !memcmp(h.queue[1].data,offset,sizeof offset));
    assert(h.queue[2].len==5 && h.queue[2].data[0]==39);
    assert(!role_due(wrap,r.due) && role_due(r.due,r.due));
    assert(r.due==2*ROLE_LEAD_SLOTS-4);
    assert(role_lmp(&r,&h,&local,0,host_request,1) && h.count==2);
    const uint8_t wrong[]={6,19};
    assert(!role_lmp(&r,&h,&local,0,wrong,2) && r.phase==ROLE_REQUEST);
    struct role_trial cancel=r;
    struct bt_host queued=h;
    const uint8_t offset_rejected[]={9,52,0x21};
    assert(role_lmp(&cancel,&queued,&local,0,offset_rejected,3) && cancel.phase==ROLE_ABORT);
    bt_host_ack(&h);
    bt_host_ack(&h);
    assert(role_lmp(&r,&h,&local,0,accepted,2) && r.phase==ROLE_ACCEPTED);
    assert(role_lmp(&r,&h,&local,0,refused,3) && r.phase==ROLE_FALLBACK);
    r=(struct role_trial){.known=true,.features=ROLE_BITS};
    h=(struct bt_host){.count=BT_HOST_QUEUE-1};
    assert(role_lmp(&r,&h,&local,0,host_request,1));
    assert(r.phase==ROLE_FALLBACK && h.count==BT_HOST_QUEUE && GET(ROLE_FULL));
}

// Fake one bound peer on a deterministic clock. Radio input is modulated
// baseband samples, output is decoded from the driver's actual staged bits.
enum scenario { OK, REFUSE, UNSUPPORTED, RECOVER, NO_ID, NO_ACK, DROP_FIRST, NO_REPLY, DELAYED, PENDING, OFFSET, STEP, MEASURED, RESYNC, GAP, SILENCE, PACED, PACED_GAP, MIXED, CODED };
static enum scenario mode;
static int skew_samples,step_samples=36;
static bool name_reply,preference_seen;
static unsigned staged_mhz,rx_mhz;
static uint8_t staged[400];
static size_t length;
static uint64_t now;
static const uint64_t epoch0=10ULL*FRAME;
static const uint32_t clock0=ROLE_CLOCK_MASK-63; // switch crosses clock wrap
static bool requested, answered, complete, promoted, setup;
static unsigned hid_sent, hid_acked;
// Peer setup, both inbound L2CAP channels, both config exchanges and a
// 54-byte DS3 input split across two full DH1s. Each PDU waits for ARQN.
static const struct { uint8_t kind,llid,len,p[27]; } inbound[]={
    {BT_TYPE_DM1,3,1,{99}},
    {BT_TYPE_DH1,2,12,{8,0,1,0,2,1,4,0,0x11,0,80,0}},
    {BT_TYPE_DH1,2,12,{8,0,1,0,2,2,4,0,0x13,0,81,0}},
    {BT_TYPE_DH1,2,12,{8,0,1,0,4,3,4,0,64,0}},
    {BT_TYPE_DH1,2,14,{10,0,1,0,5,1,6,0,64,0}},
    {BT_TYPE_DH1,2,12,{8,0,1,0,4,4,4,0,65,0}},
    {BT_TYPE_DH1,2,14,{10,0,1,0,5,2,6,0,65,0}},
    {BT_TYPE_DH1,2,27,{50,0,65,0,0xa1,1,[8]=64,[11]=22,[14]=47}},
    {BT_TYPE_DH1,1,27,{[26]=0xa5}},
};
static void changed(bool open,const uint8_t peer[6]) { (void)open; (void)peer; }
static void ready(void) {}
static uint32_t instant;
static int last_tx;
static bool guest_reply;
enum { MIXED_REPORTS=GUEST_FRAMES/GUEST_PERIOD };
static unsigned guest_part,guest_first,guest_due_slot,first_report_slot,observed_reports;
static bool guest_pending,lost_ack,lost_first;
static unsigned idle_replies;
static unsigned wait_start,max_gap,skipped,muted;
static unsigned sent,confirmed;
uint64_t radio_now(void) { return now; }
void radio_sleep_until(uint32_t t) { if (t>now) now=t; }
void radio_gain(int g) { assert(g>=0 && g<=RADIO_GAIN_MAX); }
int radio_tune(unsigned mhz) { rx_mhz=mhz; return 0; }
int radio_stage_long(const uint8_t *head,const uint8_t *raw,size_t n,unsigned mhz) {
    abort();
}
int radio_stage(const uint8_t *bits,size_t n,unsigned mhz) {
    assert(n<=sizeof staged);
    memcpy(staged,bits,n);
    length=n;
    staged_mhz=mhz;
    return 0;
}
static bool new_net(void) {
    return GET(ROLE_ID) && trial.phase!=ROLE_FALLBACK;
}
static uint64_t origin(void) { return epoch0+(new_net() ? 312*US : 0); }
static unsigned slot(uint64_t t) { return (t-origin()+SLOT/2)/SLOT; }
static uint32_t clk(unsigned s) { return (clock0+2*s)&ROLE_CLOCK_MASK; }
// Reconstruct the controller's clock solely from the over-air FHS and
// advertised offset. Count the new frame boundary inside the FHS slot too.
static uint32_t advertised;
static uint64_t first_edge;
static uint32_t peer_clock(uint64_t t) {
    assert(t>=first_edge);
    return ((advertised+1+(t-first_edge)/FRAME)*4)&ROLE_CLOCK_MASK;
}
int radio_send(uint64_t t,unsigned next) {
    unsigned s=slot(t);
    if (new_net()) assert(t==origin()+(uint64_t)s*SLOT);
    assert(t>=now+RADIO_LEAD_US*US && (int)s>last_tx);
    if ((mode==GAP || mode==SILENCE || mode==PACED_GAP) && wait_start && !GET(ROLE_INPUTS)) {
        unsigned gap=s-last_tx;
        if (gap>max_gap) max_gap=gap;
        skipped+=gap/2-1; // one transmit opportunity per slot pair
    }
    last_tx=s;
    assert(s<400+(mode==MIXED ? 2*GUEST_FRAMES : 0));
    rx_mhz=next;
    now=t+length*US;
    const struct bt_fhs *net=(s%2 || !GET(ROLE_ID)) ? &old : &local;
    if (mode==MIXED && net==&local && wait_start && !GET(GUEST_BEACONS)) {
        uint8_t expected[400];
        size_t n=guest_beacon(local.lap,local.uap,clk(s),expected);
        if (n==length && !memcmp(staged,expected,n)) {
            assert(staged_mhz==role_mhz(net,0));
            return 0;
        }
    }
    assert(staged_mhz==role_mhz(net,clk(s)));
    uint8_t ac[68];
    bt_id_packet(net->lap,ac);
    assert(!memcmp(staged,ac,sizeof ac));
    struct bt_header header;
    bool ok;
    uint8_t seed=(clk(s)>>1)&63;
    bt_decode_header(staged+72,seed,net->uap,&header,&ok,NULL);
    if (mode==MIXED && ok && header.lt_addr==GUEST_ADDR) {
        assert(net==&local && header.type==BT_TYPE_POLL && GET(GUEST_BEACONS));
        if (!guest_first) guest_first=guest_due_slot=s;
        if (guest_pending && header.arqn) {
            // Lose the first final ACK. The receiver must keep polling
            // and accept the repeated second half exactly once.
            if (guest_part==1 && !lost_ack) lost_ack=true;
            else {
                if (++guest_part%2==0) guest_due_slot+=2*GUEST_PERIOD;
                guest_pending=false;
            }
        }
        // Every first half stays on its original deadline, even
        // after the extra turn spent repeating a second half.
        if (!guest_pending && !(guest_part&1) && s>=guest_due_slot) assert(s==guest_due_slot);
        guest_pending=(guest_part&1) || s>=guest_due_slot;
        guest_reply=true;
        return 0;
    }
    assert(ok && header.lt_addr==net->lt_addr);
    if (net==&old && header.arqn) confirmed=sent;
    if (net==&local && header.arqn) hid_acked=hid_sent;
    if (header.type==BT_TYPE_FHS) {
        struct bt_fhs got;
        assert(instant==clk(s) || GET(ROLE_FHS));
        assert(length==366 && net==&old);
        assert(bt_decode_page_fhs(staged+72,length-72,seed,old.uap,&got));
        assert(got.lap==local.lap && got.uap==local.uap && got.nap==local.nap);
        assert(got.lt_addr==1 && got.clk27_2==(clk(s-2)>>2));
        advertised=got.clk27_2;
        first_edge=t+(offset[1]+256*offset[2])*US;
    } else if (header.type==BT_TYPE_POLL) {
        assert(net==&local && (GET(ROLE_ACK) || !header.arqn));
        assert(t>=first_edge+FRAME && (t-first_edge)%FRAME==0);
        assert(peer_clock(t)==clk(s));
    } else if (header.type==BT_TYPE_DM1) {
        uint8_t llid,data[32];
        size_t n;
        assert(bt_decode_acl(staged+72,length-72,&header,net->uap,seed,&llid,data,&n,&ok));
        assert(ok && llid==3);
        if (data[0]==79) assert(mode==DELAYED);
        else if (data[0]==4) {
            assert(net==&local && mode==PENDING && !answered);
            name_reply=true;
        } else if (data[0]==80) assert(n==9 && (data[1]&ROLE_BITS)==ROLE_BITS);
        else if (data[0]==105) assert(n==9 && !memcmp(data,offset,n));
        else if (data[0]==39) {
            assert(n==5 && !requested);
            requested=true;
            instant=(data[1]|data[2]<<8|data[3]<<16|(uint32_t)data[4]<<24)<<1;
            assert(!(instant&3) && ((instant-clk(s))&ROLE_CLOCK_MASK)>=64);
        } else if (data[0]==6) {
            assert(n==2 && data[1]==51 && !answered);
            promoted=net==&local;
            answered=true;
            if (!promoted) complete=true;
        } else if (data[0]==98) {
            assert(answered && promoted && n==1);
            setup=true;
        } else if (mode==CODED && data[0]==72) {
            assert(promoted && n==2 && data[1]==3 && !preference_seen);
            preference_seen=true;
        } else {
            // A promoted peer that never enables CQDDR must see no
            // unsolicited preference or multi-slot advertisement.
            assert(!promoted && (data[0]==72 || data[0]==90));
        }
    }
    if (mode==MIXED && GET(ROLE_INPUTS)!=observed_reports) {
        assert(GET(ROLE_INPUTS)==observed_reports+1);
        observed_reports++;
        if (!first_report_slot) first_report_slot=s;
        assert(s-first_report_slot==2*GUEST_PERIOD*(GET(ROLE_INPUTS)-1));
    }
    if (GET(ROLE_INPUTS)==(mode==MIXED ? MIXED_REPORTS : 1)) complete=true;
    return complete ? -ECANCELED : 0;
}
enum { STREAM_SAMPLES=PACKET_SAMPLES+4*LEAD_SAMPLES };
static uint32_t samples[STREAM_SAMPLES] __attribute__((aligned(16)));
static void synthesize(uint64_t at) {
    unsigned s=slot(at);
    uint8_t bits[400];
    size_t n;
    memset(samples,0,sizeof samples);
    if (guest_reply) {
        guest_reply=false;
        // Miss the first half of report two. Its retry must not
        // move the deadline for report three or any later report.
        if (guest_part==2 && guest_pending && !lost_first) {
            lost_first=true;
            return;
        }
        // Lose the first idle confirmation after report three. One
        // more NULL should suffice before polling pauses again.
        if (guest_part==6 && !guest_pending && ++idle_replies==1) return;
        uint8_t raw[54];
        guest_report(raw,guest_part/2);
        bool has_data=guest_pending;
        bool second=guest_part&1;
        struct bt_header h={.lt_addr=GUEST_ADDR,.flow=1,.seqn=!second,
                            .type=has_data?BT_TYPE_DH1:BT_TYPE_NULL};
        assert(rx_mhz==role_mhz(&local,clk(s)));
        n=bt_encode_packet(local.lap,local.uap,(clk(s)>>1)&63,&h,NULL,
                           second?1:2,raw+(second?27:0),has_data?27:0,bits);
    } else if ((s&1) && !GET(ROLE_ID)) {
        assert(rx_mhz==role_mhz(&old,clk(s)));
        if (mode==NO_ID || (mode==DROP_FIRST && GET(ROLE_FHS)==1)) return;
        n=bt_id_packet(old.lap,bits);
    } else {
        const struct bt_fhs *net=(s&1) ? &local : &old;
        assert(rx_mhz==role_mhz(net,clk(s)));
        if ((s&1) && (mode==NO_ACK || (mode==DROP_FIRST && GET(ROLE_POLLS)==1))) return;
        const uint8_t *p=NULL;
        uint8_t unsupported[9]={78}, response[9]={81,ROLE_BITS}, name[]={2,0};
        size_t len=0;
        uint8_t seq=1;
        uint8_t kind=net==&old ? BT_TYPE_POLL : BT_TYPE_NULL, llid=3;
        uint8_t automatic=ROLE_AUTO<<1|1, coded[54];
        if (net==&local && setup && mode==CODED && hid_acked>=1) {
            // Enable CQDDR, then ignore the preference. The full report
            // must still pass through four error-corrected DM1 fragments.
            if (hid_acked==1) {
                kind=BT_TYPE_DM1; p=&automatic; len=1;
            } else if (hid_acked<8) {
                unsigned i=hid_acked-1;
                kind=inbound[i].kind; llid=inbound[i].llid;
                len=inbound[i].len; p=inbound[i].p;
            } else if (hid_acked<12) {
                memcpy(coded,inbound[7].p,27);
                memcpy(coded+27,inbound[8].p,27);
                kind=BT_TYPE_DM1;
                llid=hid_acked==8 ? 2 : 1;
                p=coded+17*(hid_acked-8);
                len=hid_acked==11 ? 3 : 17;
            }
            seq=1^(hid_acked&1);
            hid_sent=hid_acked+(len!=0);
        } else if (net==&local && setup && (mode==MIXED || hid_acked<sizeof inbound/sizeof *inbound)) {
            // Same quiet period with valid NULL replies or no RF response.
            if ((mode==GAP || mode==SILENCE || mode==PACED_GAP || mode==MIXED) && hid_acked==7 && !wait_start) {
                wait_start=s;
                if (mode==MIXED) SET(LED_READY,1);
            }
            unsigned gap=2*(BUSY_FRAMES+2*POLL_FRAMES);
            // After the quiet interval offer one physical half every
            // nine frames, independently of the guest's ACKs.
            if (mode==MIXED && wait_start) gap+=(hid_acked-7)*GUEST_PERIOD;
            if (wait_start && s-wait_start<gap) {
                if (mode==SILENCE) { muted++; return; }
            } else {
                unsigned i=hid_acked<7 ? hid_acked : 7+(hid_acked-7)%2;
                kind=inbound[i].kind;
                llid=inbound[i].llid;
                len=inbound[i].len;
                p=inbound[i].p;
                seq=1^(hid_acked&1);
                hid_sent=hid_acked+1;
            }
        } else if (mode==DELAYED && !confirmed) {
            p=host_request; len=1; sent=1;
        } else if (mode==DELAYED && confirmed==1) {
            if (trial.phase==ROLE_QUERY && trial.due==clk(s+2)) {
                p=response; len=9; seq=0; sent=2;
            }
        } else if (mode==PENDING && trial.phase==ROLE_ACCEPTED && trial.due==clk(s+2)) {
            p=name; len=2; seq=0; sent=4;
        } else if (!confirmed) { p=mode==UNSUPPORTED ? unsupported : features; len=9; sent=1; }
        else if (confirmed==1) { p=host_request; len=1; seq=0; sent=2; }
        else if (confirmed==2 && requested && trial.phase==ROLE_REQUEST && mode!=NO_REPLY) {
            sent=3;
            p=mode==REFUSE ? refused : accepted;
            len=mode==REFUSE ? 3 : 2;
        }
        struct bt_header h={.lt_addr=net->lt_addr,.flow=1,.arqn=net==&old || GET(ROLE_ACK),
                            .type=p && net==&old ? BT_TYPE_DM1 : kind,.seqn=seq};
        n=bt_encode_packet(net->lap,net->uap,(clk(s)>>1)&63,&h,NULL,llid,p,len,bits);
    }
    float i[PACKET_SAMPLES],q[PACKET_SAMPLES];
    assert(n*SPS+LEAD_SAMPLES<=PACKET_SAMPLES);
    bt_gfsk_modulate(bits,n,SPS,0.32f,0.5f,0,1.f,i,q);
    // Change the edge only when the simulated peer moves to the new clock.
    int delay=skew_samples;
    if (mode==STEP && !GET(ROLE_ID)) delay=0;
    if (mode==MEASURED) delay=GET(ROLE_ID) ? 32 : -4;
    // Replay the observed +36 sample step after setup, on the first
    // input instead of the handoff. The peer holds it until acknowledged.
    if (mode==RESYNC && hid_sent>=8) delay=step_samples;
    int shift=(s&1) ? delay-(int)(at+8*US-(origin()+(uint64_t)s*SLOT))/RADIO_SAMPLE : 0;
    // A packet starting before the fine capture is inaudible. On
    // retransmission its access code must fit in the recovery window.
    if (mode==RESYNC && LEAD_SAMPLES-8+shift<0) return;
    assert(LEAD_SAMPLES-8+shift>=0 && LEAD_SAMPLES-8+shift+(int)n*SPS<=STREAM_SAMPLES);
    for (size_t j=0;j<n*SPS;j++)
        samples[LEAD_SAMPLES-8+shift+j]=((lrintf(i[j]*150)&1023)<<10)|(lrintf(q[j]*150)&1023);
}
int radio_capture(size_t count,uint64_t at,const uint32_t **words,uint64_t *t0,
                  void (*work)(void *),void *arg) {
    assert(count<=STREAM_SAMPLES && at>=now);
    *t0=at;
    now=at;
    if (work) work(arg);
    synthesize(at);
    *words=samples;
    now=at+count*RADIO_SAMPLE;
    return 0;
}
int radio_stream(bool keep,size_t first,uint64_t at,uint64_t *t0,void (*work)(void *),
                 radio_stream_fn_t fn,void *arg) {
    const uint32_t *words;
    radio_capture(STREAM_SAMPLES,at,&words,t0,work,arg);
    size_t need=fn(arg,words,0,first);
    if (need>first) fn(arg,words+first,first,STREAM_SAMPLES-first);
    // Force a clean final-frame arrival for the two deadline tests. The
    // ordinary cases exercise the real confidence and retransmit policy.
    if ((mode==PENDING || mode==DELAYED) && trial.due==clk(slot(at)+2)) packet.weak=0;
    return 0;
}
static void run(enum scenario which) {
    memset(trace,0,sizeof trace);
    // A previous connection in the same 30 s trial left diagnostics.
    SET(ROLE_ACK,1); SET(ROLE_INPUTS,17); SET(ROLE_ID,1);
    SET(ROLE_MISSES,1); SET(ROLE_MAX_MISSES,1); SET(ROLE_IDLE_SKIPS,1);
    SET(ROLE_SKEW,1); SET(ROLE_RELOCK_SHIFT,1);
    if (which==RECOVER) {
        SET(ROLE_STATE,ROLE_CENTRAL);
        SET(ROLE_INPUTS,0);
    }
    name_reply=preference_seen=false;
    role_self=local;
    mode=which;
    SET(ROLE_PACE,mode==PACED || mode==PACED_GAP);
    SET(GUEST_MODE,mode==MIXED);
    guest_part=guest_first=guest_due_slot=first_report_slot=observed_reports=0;
    guest_pending=lost_ack=lost_first=false;
    idle_replies=0;
    guest_reply=false;
    last_tx=-1;
    wait_start=max_gap=skipped=muted=0;
    sent=confirmed=0;
    now=0;
    requested=answered=complete=promoted=setup=false;
    hid_sent=hid_acked=0;
    // Next power of two for the full run of 49-byte reports.
    uint8_t input[65536]={0};
    _Static_assert(sizeof input>=49*MIXED_REPORTS,"increase the test FIFO");
    struct spp_link l={.rx_gain=-1,.name="test",.rx={.size=sizeof input,.buf=input},.changed=changed,.rx_ready=ready};
    struct link_start start={.first=clock0,.epoch=epoch0,.fhs=&old,.gain=settle(SCAN_GAIN,150)};
    int rc=link_run(&l,&start);
    assert(rc==-ECANCELED && answered && complete);
    assert(promoted==(mode==OK || mode==DROP_FIRST || mode>=DELAYED));
    if (mode==PENDING) assert(name_reply);
    if (mode==STEP) {
        assert(GET(ROLE_POLL_SYNC)==1 && GET(ROLE_POLL_RX)==1);
        assert(abs((int32_t)GET(ROLE_POLL_SHIFT)-skew_samples)<=SPS/4);
    }
    if (mode==RESYNC) {
        assert(GET(ROLE_SEARCHES)==1 && GET(ROLE_RELOCKS)==1);
        assert(GET(ROLE_MISSES)==1 && GET(ROLE_MAX_MISSES)==1 && !GET(ROLE_IDLE_SKIPS));
        assert(abs((int32_t)GET(ROLE_RELOCK_SHIFT)-step_samples)<=SPS/4);
    }
    if (mode==STEP) assert(abs((int32_t)GET(ROLE_SKEW)-skew_samples)<=SPS/4);
    if (mode==GAP || mode==SILENCE || mode==PACED_GAP) {
        if (mode==PACED_GAP) {
            assert(!GET(ROLE_IDLE_SKIPS) && max_gap==2*3 && skipped);
            assert(GET(ROLE_SEARCHES)==GET(ROLE_RELOCKS) && GET(ROLE_SEARCHES)>0);
        } else assert(GET(ROLE_IDLE_SKIPS)==skipped);
        if (mode==GAP) assert(skipped);
        assert((mode==SILENCE)==(muted>0));
        assert(GET(ROLE_MISSES)==muted && GET(ROLE_MAX_MISSES)==muted);
    }
    if (!promoted) {
        assert(!GET(ROLE_MISSES) && !GET(ROLE_MAX_MISSES) && !GET(ROLE_IDLE_SKIPS));
        assert(!GET(ROLE_SKEW) && !GET(ROLE_RELOCK_SHIFT));
    }
    if (mode==MEASURED) {
        // Physical capture, -4 samples on ID and another +36 on POLL.
        assert((int32_t)GET(ROLE_ID_SHIFT)==-4 && GET(ROLE_POLLS)==1);
        assert(abs((int32_t)GET(ROLE_POLL_SHIFT)-36)<=SPS/4);
    }
    if (mode==DELAYED) assert(!GET(ROLE_TIMEOUT));
    unsigned reports=mode==MIXED ? MIXED_REPORTS : promoted;
    assert(GET(ROLE_ACK)==promoted && GET(ROLE_INPUTS)==reports);
    if (promoted) {
        assert(GET(LMP_SETUP)==1 && GET(CONTROL)==1 && GET(INTERRUPT)==1 && GET(ENABLE)==1);
        assert(spp_ring_used(&l.rx)==49*reports && GET(ROLE_PREF)==(mode==CODED));
        if (mode==CODED) assert(preference_seen && GET(ROLE_AUTO_RATE)==1 && GET(ROLE_DM1)==4);
        for (unsigned i=0;i<reports;i++)
            assert(input[i*49]==1 && input[i*49+3]==64 && input[i*49+48]==0xa5);
    }
    assert(GET(ROLE_STATE)==(promoted?ROLE_CENTRAL:ROLE_FALLBACK));
    if (mode==NO_ID) assert(GET(ROLE_FHS)==16 && !GET(ROLE_POLLS) && GET(ROLE_TIMEOUT)==2);
    if (mode==NO_ACK) assert(GET(ROLE_ID)==1 && GET(ROLE_POLLS)==16 && GET(ROLE_TIMEOUT)==3);
    if (mode==REFUSE) assert(GET(ROLE_REJECT)==0x21 && !GET(ROLE_FHS));
    if (mode==UNSUPPORTED || mode==RECOVER) assert(!requested && !GET(ROLE_FHS));
    if (mode==DROP_FIRST) assert(GET(ROLE_FHS)==2 && GET(ROLE_POLLS)==2);
    if (mode==NO_REPLY) assert(GET(ROLE_TIMEOUT)==1 && !GET(ROLE_FHS));
}
static void guest_test(void) {
    uint8_t bits[400],ac[68];
    const unsigned c=GUEST_MASK-3;
    size_t n=guest_beacon(local.lap,local.uap,c,bits);
    bt_id_packet(local.lap,ac);
    float i[GUEST_SCAN],q[GUEST_SCAN];
    for (unsigned corrupt=0;corrupt<=1;corrupt++) {
        if (corrupt) bits[n-5]^=1;
        memset(samples,0,sizeof samples);
        bt_gfsk_modulate(bits,n,SPS,.32f,.5f,0,1.f,i,q);
        for (size_t j=0;j<n*SPS;j++)
            samples[2*LEAD_SAMPLES-8+j]=((lrintf(i[j]*150)&1023)<<10)|(lrintf(q[j]*150)&1023);
        unsigned clock;
        int edge;
        bool ok=guest_sync(&guest.rx,samples,ac,local.lap,local.uap,&clock,&edge);
        assert(ok==!corrupt);
        if (ok) assert(clock==c && abs(edge-2*LEAD_SAMPLES)<=SPS/4);
    }
    struct guest_sink sink={0};
    struct bt_header h={.lt_addr=1,.type=BT_TYPE_DH1,.seqn=1};
    uint8_t raw[54];
    guest_report(raw,0);
    guest_accept(&sink,h,2,raw,27);
    assert(!sink.half && !sink.ack);
    h.lt_addr=GUEST_ADDR;
    guest_accept(&sink,h,2,raw,27);
    guest_accept(&sink,h,2,raw,27);
    assert(sink.half && sink.ack && sink.duplicates==1 && !sink.reports);
    h.seqn=0;
    raw[53]=1;
    guest_accept(&sink,h,1,raw+27,27);
    assert(!sink.ack && sink.invalid==1 && !sink.reports);
    raw[53]=GUEST_ADDR;
    guest_accept(&sink,h,1,raw+27,27);
    assert(sink.ack && !sink.half && sink.reports==1);
}
static void rate_test(void) {
    struct spp_link l={.name="test"};
    struct bt_host h={0};
    const uint8_t automatic[]={ROLE_AUTO<<1|1,0};
    struct work w={.master=true,.l=&l,.h=&h,.llid=3,.data=automatic,.size=1};
    trial.phase=ROLE_CENTRAL;
    handle_payload(&w); // too early
    w.setup_complete=true;
    w.size=2;
    handle_payload(&w); // malformed
    assert(!h.count && !GET(ROLE_PREF) && GET(ROLE_AUTO_RATE)==1);
    h.count=BT_HOST_QUEUE;
    w.size=1;
    handle_payload(&w);
    assert(!w.preferred && GET(ROLE_FULL) && h.count==BT_HOST_QUEUE);
    h.count=0;
    w.size=1;
    handle_payload(&w);
    w.size=1;
    handle_payload(&w);
    assert(w.preferred && h.count==1 && GET(ROLE_PREF)==1);
    assert(h.queue[0].llid==3 && h.queue[0].len==2);
    assert(h.queue[0].data[0]==72 && h.queue[0].data[1]==3);
    memset(trace,0,sizeof trace);
}
int main(void) {
    bt_dh_init();
    guest_test();
    rate_test();
    negotiation();
    for (int i=OK;i<=NO_REPLY;i++) run(i);
    run(DELAYED);
    run(PENDING);
    run(MEASURED);
    run(RESYNC);
    for (step_samples=-10*SPS;step_samples<=10*SPS;step_samples+=2*SPS)
        if (step_samples) run(RESYNC);
    for (unsigned i=0;i<4;i++) {
        const unsigned expected[]={3,1,2,9};
        assert(role_stride(i*2400)==expected[i]);
        assert(role_stride((i+1)*2400-1)==expected[i]);
    }
    run(CODED);
    run(MIXED);
    printf("Mixed: pad %u, guest %u, acknowledged %u, polls %u, saved %u, duplicates %u\n",
           GET(ROLE_INPUTS),GET(GUEST_REPORTS),guest_part/2,GET(GUEST_POLLS),GET(GUEST_SAVED),GET(GUEST_DUP));
    assert(GET(GUEST_BEACONS)==1 && GET(GUEST_REPORTS)==guest_part/2 && guest_part/2>=MIXED_REPORTS);
    assert(first_report_slot && (unsigned)last_tx-first_report_slot==2*GUEST_PERIOD*(MIXED_REPORTS-1));
    assert(lost_ack && GET(GUEST_DUP)==1 && GET(GUEST_SAVED)>0);
    assert(lost_first && idle_replies==2);
    assert(!GET(GUEST_LATE) && !GET(GUEST_INVALID) && GET(GUEST_RX)+2==GET(GUEST_POLLS));
    run(PACED_GAP);
    run(PACED);
    assert(GET(ROLE_STRIDE)==3);
    run(SILENCE);
    run(GAP);
    printf("Longest gap after idle: %u slots\n",max_gap);
    assert(max_gap<=4);
    for (skew_samples=-16;skew_samples<=16;skew_samples+=4) run(OFFSET);
    for (skew_samples=-4*SPS;skew_samples<=4*SPS;skew_samples+=4) run(STEP);
    puts("PASS BR handoff, nonzero slot offset, fixed skew at +/-1 us, timing steps at +/-4 us, wrap, late features, queue preservation, fallback and HID input");
}
