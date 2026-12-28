#!/bin/bash
# Host checks and replay. Needs a C compiler, no board. Writes only results.txt.
set -eo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover)
cc "${flags[@]}" scheduler.c test.c -o "$out/test"
cc "${flags[@]}" scheduler.c replay.c -o "$out/replay"
cc "${flags[@]}" -I../../components/classic_spp/bt_br/include -I../../main -I../../link -I../../tests \
    -Wno-unused-parameter scheduler.c players.c ../../link/hid_host.c -o "$out/players"
"$out/test"
"$out/players"
"$out/replay" ../../docs/evidence/slot-final.csv > "$out/results.txt"
cp "$out/results.txt" results.txt
echo "PASS replay, see results.txt"
