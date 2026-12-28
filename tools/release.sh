#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-or-later
# Build exactly HEAD in an empty directory. Never package a local flash dump,
# an old sdkconfig, a generated peer.h or a developer's component checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
tag=${1:?Usage: bash tools/release.sh vMAJOR.MINOR.PATCH}
[[ $tag =~ ^v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$ && ${#tag} -lt 32 ]] || {
    echo 'Use a numeric vMAJOR.MINOR.PATCH that fits the 31-byte ESP-IDF version field.' >&2; exit 1;
}
git diff --quiet HEAD -- || { echo 'Commit or stash tracked changes before building HEAD.' >&2; exit 1; }
out="$PWD/build-releases/$tag"
[[ ! -e $out ]] || { echo "Move the existing $out before rebuilding." >&2; exit 1; }
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
git archive HEAD | tar -xf - -C "$temp"
cd "$temp"
STUDIO_VERSION="$tag" bash tools/studio-build.sh "$temp/images"
bash tests/run.sh
python - "$tag" <<'PY'
from pathlib import Path
import hashlib, sys
images = Path("images")
app = (images / "ds3bridge.bin").read_bytes()
if app[48:80].split(b"\0")[0] != sys.argv[1].encode() or app[80:90] != b"ds3bridge\0":
    sys.exit("Unexpected app project or version. Check ESP-IDF and the tag.")
if hashlib.sha256((images / "partition-table.bin").read_bytes()).hexdigest() != "7f00b6c042a89b15b0cac534f82ed988caf29278ff5700b0c511eb1b5bb7c820":
    sys.exit("Layout changed. Review compatibility and update Studio before releasing.")
(images / "ds3bridge.bin").rename(images / "ds3bridge-studio-v1.bin")
PY
up=refs/esp32s3-classic-bt/components/classic_spp/third_party/esp-sdr
{
    echo "DS3 receiver $tag • https://github.com/Cachaza/esp32-s3-ds3-bridge/tree/$tag"
    echo "Sources and build instructions in docs/setup.md and tools/prepare.py"
    echo "Includes yu1745/esp32s3-classic-bt at f0adc3366c8cab58a45f3218321f99901154dcd3"
    cat LICENSE "$up/UPSTREAM.txt" "$up/LICENSE"
    echo 'ESP-IDF v6.1.1 and PHY libraries'
    cat "$IDF_PATH/LICENSE" "$IDF_PATH/components/esp_phy/lib/LICENSE"
    for component in managed_components/*; do echo "$component"; cat "$component/LICENSE"; done
} > images/NOTICES.txt
(cd images && shasum -a 256 *.bin NOTICES.txt > SHA256SUMS.txt)
mkdir -p "$out"
cp images/* "$out/"
echo "Attach all files in $out to the GitHub release for $tag."
