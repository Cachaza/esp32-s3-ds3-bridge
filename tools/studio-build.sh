#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Build from a checkout without a private peer.h, in an activated IDF shell.
set -euo pipefail
cd "$(dirname "$0")/.."
dest=${1:?Pass the absolute path to the Studio firmware directory}
[[ "$dest" = /* && ! -e .local/peer.h ]] || { echo "Use a clean checkout without .local/peer.h and an absolute output path." >&2; exit 1; }
mkdir -p .local
python tools/prepare.py
idf.py -B build-studio -DDS3_ROLE_LAB=OFF -DPROJECT_VER="${STUDIO_VERSION:-dev}" build
app=build-studio/ds3bridge.bin
bytes=$(wc -c < "$app")
# Reserve the final 4 KiB erase sector of the 1 MiB factory partition.
(( bytes <= 0xff000 )) || { echo "App size $bytes exceeds 1044480 bytes. Reduce app to preserve the binding sector." >&2; exit 1; }
grep -aq 'DS3BIND1' "$app" || { echo 'Missing installer binding reader. Clean the build and try again.' >&2; exit 1; }
mkdir -p "$dest"
cp build-studio/bootloader/bootloader.bin build-studio/partition_table/partition-table.bin "$app" "$dest"
