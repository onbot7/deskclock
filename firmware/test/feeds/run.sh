#!/usr/bin/env bash
# Host tests for main/feeds/*.c: each test_*.c is built with the feed modules
# and IDF's cJSON under ASan/UBSan, then run.
#   firmware/test/feeds/run.sh
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
FEEDS="$HERE/../../main/feeds"
CJSON="${IDF_PATH:-/home/onbot/esp/esp-idf}/components/json/cJSON"
OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
for t in "$HERE"/test_*.c; do
    name=$(basename "$t" .c)
    gcc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$FEEDS" -I"$CJSON" -o "$OUT/$name" "$t" "$FEEDS"/*.c "$CJSON/cJSON.c" -lm
    "$OUT/$name"
done
