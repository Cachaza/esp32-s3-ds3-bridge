#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
    -I../../components/classic_spp/bt_br/include -I../../main -I../../link -I../../tests \
    -Imain -I../scheduler ../scheduler/scheduler.c main/links.c test.c ../../link/hid_host.c -o "$d/air"
"$d/air"
b=../../components/classic_spp
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
    -I"$b"/bt_br/include -I"$b"/src -I../../main -I../../link -I../../tests -Imain -I../scheduler \
    packet_test.c "$b"/src/spp_packet.c "$b"/bt_br/src/{bt_bb,bt_rx,bt_gfsk}.c -lm -o "$d/packet"
"$d/packet"
