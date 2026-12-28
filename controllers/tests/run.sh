#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
mkdir -p .local
cc -std=c11 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover \
   -Icontrollers/radio/classic_spp/bt_br/include -Icontrollers/main -Imain -Ilink \
   controllers/main/classic_host.c controllers/tests/controllers.c -lm -o .local/controllers-test
.local/controllers-test
bash controllers/tests/session.sh
