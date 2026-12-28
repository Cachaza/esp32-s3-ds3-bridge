#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")/.."
mkdir -p .local
python3 tests/check_latency.py
bash tests/dispatch.sh
bash tests/delivery.sh
bash tests/usb.sh
cc -std=c11 -O1 -Wall -Werror -Ilink tests/binding.c -o .local/binding-test
.local/binding-test
bash tests/endpoint.sh
bash tests/session.sh
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover -ffp-contract=off -Imain tests/profile.c -lm -o .local/profile-test
.local/profile-test
b=components/classic_spp
cc -std=c11 -O1 -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
    -I$b/bt_br/include -Imain -Ilink -Itests link/hid_host.c tests/hid.c -o .local/hid-test
.local/hid-test
for suite in bb gfsk rx; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -I$b/bt_br/include \
       $b/bt_br/src/{bt_bb,bt_gfsk,bt_rx}.c "$b/bt_br/test/host_${suite}_test.c" -lm -o ".local/$suite"
    ".local/$suite"
done
# Clang diagnoses implicit RAND_MAX -> float conversion under -Werror.
# Make that conversion explicit in the test copy without changing the signal.
sed 's/RAND_MAX/((float)RAND_MAX)/g' "$b/bt_br/test/host_packet_test.c" > .local/packet_test.c
cc -std=c11 -O2 -g -fsanitize=undefined -fno-sanitize-recover -Wall -Wextra -Werror \
    -I$b/bt_br/include -I$b/src $b/bt_br/src/{bt_bb,bt_gfsk,bt_rx}.c $b/src/spp_packet.c \
    .local/packet_test.c -lm -o .local/packet
.local/packet
