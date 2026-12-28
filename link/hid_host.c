/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "bt_br/bt_host.h"
#include <string.h>


static unsigned le(const uint8_t *p) { return p[0] | p[1]<<8; }
static void put(uint8_t *p, unsigned v) { p[0] = v; p[1] = v>>8; }

bool bt_host_queue(struct bt_host *h, uint8_t llid, const uint8_t *p, size_t n)
{
	unsigned mtu = llid == 3 ? 17 : BT_HOST_MTU;
	if (!n || n > (BT_HOST_QUEUE-h->count)*mtu) return false;
	while (n) {
		struct bt_acl *a = &h->queue[(h->head+h->count++) % BT_HOST_QUEUE];
		a->llid = llid;
		a->len = n > mtu ? mtu : n;
		memcpy(a->data, p, a->len);
		p += a->len;
		n -= a->len;
		llid = 1;
	}
	return true;
}

void bt_host_ack(struct bt_host *h)
{
	if (h->count) { h->head = (h->head+1)%BT_HOST_QUEUE; h->count--; }
}

static bool send_sdu(struct bt_host *h, unsigned cid, const uint8_t *payload, size_t n)
{
	uint8_t buf[1024];
	if (n > sizeof(buf)-4) return false;
	put(buf, n);
	put(buf+2, cid);
	memcpy(buf+4, payload, n);
	return bt_host_queue(h, 2, buf, n+4);
}

static void signal_reply(struct bt_host *h, unsigned op, unsigned id, const uint8_t *p, size_t n)
{
	uint8_t cmd[680];
	if (n > sizeof(cmd)-4) return;
	cmd[0] = op; cmd[1] = id;
	put(cmd+2, n);
	memcpy(cmd+4, p, n);
	send_sdu(h, 1, cmd, n+4);
}

// Adapted from yu1745/esp32s3-classic-bt (AGPL-3.0-or-later).
// Preserve the ACL queue, reassembly and link ABI. Replace RFCOMM with the
// two incoming HID channels. Only the DS3 initiates a connection here.
#include "trace.h"
#ifdef DS3_ROLE_LAB
#include "role.h"
#endif
#include "timing.h"
#include "controls.h"
#include "binding.h"
enum { CTRL=64, INTR=65, INPUT_SIZE=DS3_BYTES };
static void ready(struct bt_host *h)
{
    if (h->configured != 15 || h->open) return;
    // HIDP Set_Report(Feature), Sony enable reporting (Bluepad32 DS3).
    static const uint8_t enable[]={0x53,0xf4,0x42,0x03,0,0};
    if (send_sdu(h,h->peer[0],enable,sizeof(enable))) {
        COUNT(ENABLE);
        h->open=true;
        h->led_sent=h->led_confirmed=false;
        SET(LED_READY,0);
    }
}

static void signal_command(struct bt_host *h,unsigned op,unsigned id,const uint8_t *p,size_t n)
{
    uint8_t v[12]={0};
    unsigned cid=n>=2 ? le(p) : 0;
    unsigned i=cid-CTRL;
    switch (op) {
    case 2: { // Connection request
        if (n!=4) return;
        unsigned remote=le(p+2);
        i=cid==0x13;
        put(v+2,remote);
        if (cid!=0x11 && cid!=0x13) put(v+4,2);
        else if (remote<64 || h->peer[i] || h->peer[!i]==remote) put(v+4,4);
        else { h->peer[i]=remote; put(v,CTRL+i); }
        signal_reply(h,3,id,v,8);
        if (le(v+4)) break;
        COUNT(i ? INTERRUPT : CONTROL);
        put(v,remote); put(v+2,0);
        if (!++h->ident) ++h->ident;
        h->config_id[i]=h->ident;
        signal_reply(h,4,h->ident,v,4);
        break;
    }
    case 4: // Configuration request, basic mode
        if (n<4 || i>1 || !h->peer[i] || le(p+2)) return;
        put(v,h->peer[i]);
        signal_reply(h,5,id,v,6);
        h->configured |= 1u<<(2*i);
        ready(h);
        break;
    case 5: // Configuration response
        if (n<6 || i>1 || !h->peer[i] || id!=h->config_id[i] || le(p+2) || le(p+4)) return;
        h->configured |= 2u<<(2*i);
        ready(h);
        break;
    case 6:
        if (n!=4 || i>1 || !h->peer[i] || le(p+2)!=h->peer[i]) return;
        signal_reply(h,7,id,p,n);
        h->peer[i]=0; h->configured &= ~(3u<<(2*i)); h->open=false;
        break;
    case 8: signal_reply(h,9,id,p,n); break;
    case 10:
        if (n!=2) return;
        put(v,cid);
        if (cid!=2) put(v+2,1);
        signal_reply(h,11,id,v,cid==2?8:4);
        break;
    case 1: case 7: case 11: break;
    default: signal_reply(h,1,id,v,2);
    }
}

// HIDP SET_REPORT output on the control channel. The small motor is
// binary. The large motor has 8-bit force.
static bool output(struct bt_host *h, uint32_t cmd) {
    // During a rate preview, add the numbers printed next to the lit LEDs.
    // Bit n lights LED n. Prefer a single light for rates 1 through 4.
    static const uint8_t masks[]={0,2,4,8,16,18,20,24,26,28,30};
    unsigned hz=cmd>>OUTPUT_RATE_SHIFT;
    uint8_t leds=hz && hz<sizeof(masks) ? masks[hz] : (cmd&OUTPUT_TURBO)?6:2;
    uint16_t motors=(uint16_t)cmd;
    // Finite duration (estimated 32 x 10 ms) also stops a lost-link effect.
    uint8_t report[37]={0x52,1,[3]=32,[4]=motors&1,[5]=32,[6]=motors>>8,[11]=leds};
    // Field 07 DS3. Payload offsets 5 and 6 after HIDP and report ID.
#ifdef DS3_TRIM
    if (DS3_TRIM) { report[7]=0xff; report[8]=DS3_TRIM; }
#endif
    static const uint8_t pattern[]={0xff,0x27,0x10,0,0x32};
    for (int i=0;i<4;i++) memcpy(report+12+5*i,pattern,sizeof(pattern));
    return send_sdu(h,h->peer[0],report,sizeof(report));
}

static void receive_sdu(struct bt_host *h,unsigned cid,const uint8_t *p,size_t n)
{
    if (cid==1) {
        while (n>=4) {
            unsigned len=le(p+2);
            if (!p[1] || len>n-4) return;
            signal_command(h,p[0],p[1],p+4,len);
            p+=len+4; n-=len+4;
        }
    } else if (cid==CTRL && h->open && n==1) {
        SET(HANDSHAKE,0x100u|p[0]);
        if (p[0]!=0 && !h->led_confirmed) h->led_sent=false;
        if (p[0]==0 && h->led_sent) {
            COUNT(MOTOR_ACK);
            h->led_confirmed=true;
        }
    } else if (cid==INTR && h->open) {
        if (n!=INPUT_SIZE+1 || p[0]!=0xa1 || p[1]!=1 || p[2]==0xff ||
            !h->rx_data || !h->rx_space || h->rx_space(h->ctx)<INPUT_SIZE) {
            SET(INVALID,(n<<16)|(n?p[0]<<8:0)|(n>1?p[1]:0));
            return;
        }
        // Require an input after a successful player-LED handshake. No
        // USB gamepad while merely listening, paging or configuring HID.
        if (h->led_confirmed) SET(LED_READY,1);
        stamp_input(GET(INPUTS)+1);
        h->rx_data(h->ctx,p+1,INPUT_SIZE);
        COUNT(INPUTS);
#ifdef DS3_ROLE_LAB
        if (GET(ROLE_STATE)==ROLE_CENTRAL) COUNT(ROLE_INPUTS);
#endif
        if (!h->led_sent) h->led_sent=output(h,0);
    }
}

bool bt_host_rx_ready(const struct bt_host *h) { return !h->rx_space || h->rx_space(h->ctx)>=INPUT_SIZE; }
bool bt_host_connect(struct bt_host *h,uint8_t channel) { return false; }
size_t bt_host_send_room(const struct bt_host *h) { return 0; }
bool bt_host_send(struct bt_host *h,const uint8_t *p,size_t n) { return false; }
// This callback runs on the radio core. Only consume the latest command
// when the previous ACL packet cleared. USB never touches the radio queue.
void bt_host_grant(struct bt_host *h) {
    if (!h->open || !h->led_sent || h->count) return;
    uint32_t cmd=__atomic_exchange_n(&trace[MOTOR_PENDING],0,__ATOMIC_ACQ_REL);
    if (!cmd) return;
    if (output(h,cmd)) {
        COUNT(MOTOR_TX);
        if ((uint16_t)cmd) COUNT(MOTOR_ON);
    }
}

// Match only the observed first DH1 of an already streaming DS3. The
// radio has validated its CRC, sequence and flow control. Reserve room for
// the complete report, which remains the only source of link freshness.
static void controls_ready(struct bt_host *h, const uint8_t *p) {
    if (GET(COMPLETE_ONLY) || !h->open || !h->led_confirmed || !GET(LED_READY) ||
        le(p+2)!=INTR || p[4]!=0xa1 || p[5]!=1 || p[6]==0xff ||
        !h->rx_data || !h->rx_space || h->rx_space(h->ctx)<2*INPUT_SIZE) return;
    uint8_t entry[INPUT_SIZE]={0};
    pack_controls(entry,p+5,pending_radio.first_us);
    h->rx_data(h->ctx,entry,sizeof(entry));
}

bool bt_host_receive(struct bt_host *h, uint8_t llid, const uint8_t *p, size_t n)
{
	if (llid == 2) h->used = 0;
	else if (llid != 1 || !h->used) return false;
	if (n > sizeof(h->rx)-h->used) { h->used = 0; return false; }
	memcpy(h->rx+h->used, p, n);
	h->used += n;
	if (h->used < 4) return true;
	size_t total = 4+le(h->rx);
	if (total > sizeof(h->rx) || h->used > total) { h->used = 0; return false; }
	if (llid==2 && n==BT_HOST_MTU && total==4+1+INPUT_SIZE) {
		controls_ready(h,h->rx);
	}
	if (h->used == total) {
		receive_sdu(h, le(h->rx+2), h->rx+4, total-4);
		h->used = 0;
	}
	return true;
}
