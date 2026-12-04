#!/usr/bin/env bash
# Host tests for main/led_fx.c (the LED ring's palettes, effects, gamma and
# current budget), built under ASan/UBSan and run.
#   firmware/test/led/run.sh          asserts only
#   firmware/test/led/run.sh -v       also prints the 7 pixels per effect x palette
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
MAIN="$HERE/../../main"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$MAIN" -o "$OUT/test_led_fx" "$HERE/test_led_fx.c" "$MAIN/led_fx.c" -lm
"$OUT/test_led_fx" "$@"
