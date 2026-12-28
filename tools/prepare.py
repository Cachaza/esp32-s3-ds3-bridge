"""Generate the private component copy from a pinned, unmodified upstream."""
from pathlib import Path
import argparse, shutil, subprocess
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--controllers',action='store_true',help='prepare the separate Classic controller experiment')
controllers=parser.parse_args().controllers
source=Path('refs/esp32s3-classic-bt')
rev='f0adc3366c8cab58a45f3218321f99901154dcd3'
if not (source/".git").exists():
    subprocess.run(['git','init','-q',source],check=True)
if subprocess.run(["git","-C",source,"rev-parse","--verify","HEAD"],capture_output=True).returncode:
    subprocess.run(['git','-C',source,'fetch','--depth','1','https://github.com/yu1745/esp32s3-classic-bt.git',rev],check=True)
    subprocess.run(['git','-C',source,'checkout','--detach',rev],check=True)
if subprocess.check_output(['git','-C',source,'rev-parse','HEAD']).decode().strip()!=rev:
    raise SystemExit('Expected esp32s3-classic-bt '+rev)
component=Path('components/classic_spp')
dst=Path('controllers/radio/classic_spp') if controllers else component
shutil.copytree(source/component,dst,dirs_exist_ok=True)
def patch(file,old,new):
    p=dst/file
    s=p.read_text()
    if s.count(old)!=1: raise SystemExit('Upstream changed: '+old)
    p.write_text(s.replace(old,new))
if controllers:
    # Keep upstream central paging. No inquiry scan or inbound sessions.
    patch('CMakeLists.txt','bt_br/src/bt_host.c','../../main/classic_host.c')
    patch('CMakeLists.txt','PRIV_INCLUDE_DIRS src','PRIV_INCLUDE_DIRS ../../../link ../../../main src')
    patch('bt_br/include/bt_br/bt_host.h','uint16_t peer[2];',
          'uint16_t peer[2]; uint8_t model, pending_id, config_id[2];')
    link='src/spp_link.c'
    patch(link,'#include "spp_link.h"','#include "spp_link.h"\n#include "trace.h"')
    patch(link,'/* A quarter of the time goes to inquiry scan. */',
          'vTaskDelay(1); continue; /* Outbound only. */')
    patch(link,'/* No FEC.', 'COUNT(LMP_SETUP);\n\t\t\t/* No FEC.')
    patch(link,'if (s->master) {\n\t\tconst uint8_t pdu = LMP_HOST_CONNECTION',
          'if (s->master) {\n\t\tCOUNT(PEERS);\n\t\tconst uint8_t pdu = LMP_HOST_CONNECTION')
    raise SystemExit(0)
patch('CMakeLists.txt','bt_br/src/bt_host.c','../../link/hid_host.c')
patch('CMakeLists.txt','PRIV_INCLUDE_DIRS src','PRIV_INCLUDE_DIRS ../../link ../../.local src')
patch('bt_br/include/bt_br/bt_host.h','uint16_t peer[2];','uint16_t peer[2];\n\tuint8_t config_id[2]; bool led_sent, led_confirmed;')
# Keep the upstream flow reserve of 26 fragments (684-byte maximum
# signaling reply / 27 rounded up). The remaining ten can hold both
# connection response + config pairs, two config responses, one enable,
# a two-fragment LED command and a link-management reply. Retain the full
# upstream receive buffer for signaling, including variable-length echoes.
patch('bt_br/include/bt_br/bt_host.h','#define BT_HOST_QUEUE 80','#define BT_HOST_QUEUE 36')
link='src/spp_link.c'
patch(link,'#include "spp_link.h"','#include "spp_link.h"\n#include "trace.h"\n#include "peer.h"')
patch(link,'const bool last =','SET(LMP_LAST,w->data[0] >> 1);\n\t\tconst bool last =')
patch(link,'/* No FEC.', 'COUNT(LMP_SETUP);\n\t\t\t/* No FEC.')
# Trim dead SPP/RFCOMM TX ring buffer (hid_host.c bt_host_send_room() is 0),
# unreachable outgoing central paging (DS3 initiates), and unused inquiry scan.
patch(link,
      '\tstatic uint8_t frame[BT_RFCOMM_CFC_MTU];\n'
      '\thandle_payload(w);\n'
      '\tif (wake_rx) { wake_rx = false; l->rx_ready(); }\n'
      '\tsize_t n = l->open && !w->detach ? bt_host_send_room(h) : 0;\n'
      '\tif (n > sizeof(frame)) n = sizeof(frame);\n'
      '\tif (n && (n = spp_ring_pop(&l->tx, frame, n)) != 0) {\n'
      '\t\tbt_host_send(h, frame, n);\n'
      '\t\tl->stats.tx_bytes += n;\n'
      '\t\tl->tx_ready();\n'
      '\t}',
      '\thandle_payload(w);\n'
      '\tif (wake_rx) { wake_rx = false; l->rx_ready(); }')
patch(link,'\t\tif (l->connect) {','\t\tif (false && l->connect) { /* DS3 is always the central */')
patch(link,'\tstatic uint8_t bits[366];','\tstatic uint8_t bits[68];')
patch(link,'\tconst struct bt_header hdr = { .type = BT_TYPE_FHS, .flow = 1 };\n','')
patch(link,'\t\t/* A quarter of the time goes to inquiry scan. */\n\t\tconst bool page = !l->discoverable || (now / (100000*US)) % 4 != 0;',
      '\t\tconst bool page = true;')
patch(link,'\t\tconst size_t len = page ? bt_id_packet(fhs.lap, bits)\n\t\t\t: bt_encode_packet(BT_LAP_GIAC, BT_DCI, 0x20 | ((clk >> 12) & 31), &hdr, &fhs, 0, NULL, 0, bits);',
      '\t\tconst size_t len = bt_id_packet(fhs.lap, bits);')
patch(link,'const int sample = find_id(words, RADIO_SCAN_SAMPLES','COUNT(SCANS);\n\t\tconst int sample = find_id(words, RADIO_SCAN_SAMPLES')
patch(link,'const uint64_t target = t0 + sample','COUNT(IDS);\n\t\tconst uint64_t target = t0 + sample')
patch(link,'rc = link_run(l, &s);\n\t*linked', '''COUNT(FHS_OK);
    static const uint8_t allowed[6] = DS3_PEER;
    if (memcmp(s.peer, allowed, sizeof(allowed))) return 0;
    COUNT(PEERS);
    rc = link_run(l, &s);
    *linked''')
# The upstream scan loop never sleeps when timer sleep is enabled. During
# indefinite standby yield at its existing 100 ms checkpoint for idle/WDT.
patch(link,'if (!SLEEPS) vTaskDelay(1);\n\t\t\tyielded = now = radio_now();','vTaskDelay(1);\n\t\t\tyielded = now = radio_now();')
# Measure only accepted payloads after validation and duplicate filtering.
patch(link,'#include "radio.h"', '#include "radio.h"\n#include "timing.h"')
patch(link,'last_seq = h.seqn;', '''last_seq = h.seqn;
            if (size && (llid == 1 || llid == 2))
                stamp_acl(llid, h.type, (uint32_t)(radio_now() - at) / US);''')
# The DS3 sends a 54-byte L2CAP input as two full DH1 packets. Deliver
# either half during the slack before the pre-rendered reply. All other
# traffic and tight deadlines retain the upstream next-capture path.
patch(link,'static void idle_work(void *arg)', '''static bool early_input(const struct work *w)
{
    const struct bt_host *h=w->h;
    if (w->master || w->detach || !w->open || !h->led_sent ||
        !h->led_confirmed || !GET(LED_READY) || w->size!=BT_HOST_MTU) return false;
    const uint8_t *p;
    if (w->llid==2) p=w->data;
    else if (w->llid==1 && h->used==BT_HOST_MTU) p=h->rx;
    else return false;
    return p[0]==50 && !p[1] && p[2]==65 && !p[3] && p[4]==0xa1 && p[5]==1 && p[6]!=0xff;
}

static void idle_work(void *arg)''')
patch(link,'const uint64_t target = at + slots*SLOT;', '''const uint64_t target = at + slots*SLOT;
        if (h.type==BT_TYPE_DH1 && early_input(&work)) {
            // Reserve 25 us (initial estimate under half the measured
            // 55 us before normal radio preparation). D8 tracks the
            // worst dispatch time and remaining lead on the actual board.
            uint64_t begin=radio_now();
            if (target>=begin+(RADIO_EARLY_US+25)*US) {
                handle_payload(&work);
                if (wake_rx) { wake_rx=false; l->rx_ready(); }
                uint64_t end=radio_now();
                uint32_t cost=(uint32_t)(end-begin);
                uint32_t lead=end<target ? (uint32_t)(target-end) : 0;
                if (cost>GET(MAX_DISPATCH)) SET(MAX_DISPATCH,cost);
                if (!GET(EARLY_PACKETS) || lead<GET(MIN_LEAD)) SET(MIN_LEAD,lead);
                COUNT(EARLY_PACKETS);
            } else COUNT(DEFERRED_PACKETS);
        }''')
