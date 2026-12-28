#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
set -euo pipefail
cd "$(dirname "$0")/../.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
b=components/classic_spp
# Compile the generated link loop and ID detector. Replace the IDF and the
# physical radio, keeping the on-device LMP, packet decoder and HID queue.
echo '#define CONFIG_IDF_TARGET_ESP32S3 1' > "$d/sdkconfig.h"
echo '#define CONFIG_CLASSIC_SPP_MULTI_SLOT 1' >> "$d/sdkconfig.h"
# The physical build lets the idle task run in radio pauses during long trials.
echo '#define CONFIG_CLASSIC_SPP_SLEEP 1' >> "$d/sdkconfig.h"
{
  sed -n '/^typedef struct {$/,/^} classic_spp_stats_t;/p' "$b/include/classic_spp.h" |
    sed -n '/uint32_t connections;/,/^} classic_spp_stats_t;/p' | sed '1s/^/typedef struct { /'
  sed -n '/^struct spp_link {/,/^};/p' "$b/src/spp_link.h"
  sed -n '/^#define SLOT /,/^static int find_id(/{ /^static int find_id(/!p; }
          /^struct ahead {/,/^static int page_listen(/p
          /^static int page_listen(/,/^}/{ /^static int page_listen(/!p; }' "$b/src/spp_role.c"
} > "$d/loop.h"
cc -std=c11 -O1 -Wall -Werror -g -fsanitize=address,undefined -fno-sanitize-recover \
   -DDS3_ROLE_LAB=1 -I"$d" -Iexperiments/role -Itests -Ilink -I"$b"/src -I"$b"/bt_br/include \
   experiments/role/test.c link/hid_host.c "$b"/src/{spp_lmp,spp_packet}.c \
   "$b"/bt_br/src/{bt_bb,bt_rx,bt_gfsk}.c -lm -o "$d/role"
"$d/role"
