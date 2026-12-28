#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
b=components/classic_spp
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cc -O2 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
   -Imain -Ilink -Itests -Iexperiments/scheduler -I"$b"/src -I"$b"/bt_br/include \
   experiments/dual-usb/main/main_loopback.c experiments/scheduler/scheduler.c \
   link/hid_host.c "$b"/src/spp_packet.c "$b"/bt_br/src/{bt_rx,bt_bb,bt_gfsk}.c -lm -o "$d/bench"
"$d/bench"
