#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Host tests. Opens no USB device. Run after a build, or with the repository's
# managed_components present.
set -euo pipefail
cd "$(dirname "$0")/.."
out=build-host
tiny=managed_components/espressif__tinyusb/src
[[ -d $tiny ]] || tiny=../../managed_components/espressif__tinyusb/src
mkdir -p "$out"
sed -n '/^static const uint8_t desc\[\]/,/^};/p' ../../main/usb.c > "$out/receiver_desc.h"
# Read the S3 limits from the driver in use instead of repeating them.
row=$(grep -m1 'ep_in_count = ' "$tiny/portable/synopsys/dwc2/dwc2_esp32.h")
value() { sed -E "s/.*\.$1 = ([0-9]+).*/\1/" <<< "$row"; }
flags=(-std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover)
cc "${flags[@]}" -Imain -Itests -I"$out" -I"$tiny" \
   -DEP_COUNT="$(value ep_count)" -DEP_IN_COUNT="$(value ep_in_count)" -DFIFO_WORDS="$(value otg_dfifo_depth)" \
   tests/descriptors.c -o "$out/descriptors"
"$out/descriptors"
cc "${flags[@]}" -Imain -I../../main -I../../link tests/pattern.c -o "$out/pattern"
"$out/pattern"
sed '/^#include/d' main/main.c > "$out/main_body.h"
cc "${flags[@]}" -Imain -Itests -I"$out" -I"$tiny" -I../../main -I../../link tests/session.c -o "$out/session"
"$out/session" | grep PASS
if [[ $(uname) == Darwin ]]; then
    swiftc -swift-version 5 -warnings-as-errors tools/verify.swift -o "$out/verify"
    "$out/verify" --self-test
fi
