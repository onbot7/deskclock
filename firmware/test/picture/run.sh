#!/usr/bin/env bash
# Host test for main/picture.c, the display picture pipeline: defaults are an
# identity for every RGB565 colour, greys stay grey under neutral white
# balance, exposure and every tone curve are monotonic, sharpen 0 is an
# identity. Runs once under ASan/UBSan, then once at -O2 as a benchmark.
#
#   firmware/test/picture/run.sh
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
MAIN="$HERE/../../main"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

FLAGS=(-std=c11 -Wall -Wextra -Werror -DPICTURE_TEST -I"$MAIN")
cc "${FLAGS[@]}" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
   -o "$WORK/test" "$HERE/picture_test.c" "$MAIN/picture.c" -lm
"$WORK/test"

cc "${FLAGS[@]}" -O2 -o "$WORK/bench" "$HERE/picture_test.c" "$MAIN/picture.c" -lm
"$WORK/bench" bench
