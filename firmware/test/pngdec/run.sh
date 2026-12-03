#!/usr/bin/env bash
# Host regression test for main/pngdec.c.
#
# gen_corpus.py writes ~400 PNGs (every colour type and bit depth, all five
# filters, Adam7, split IDATs, stored and compressed zlib, power-of-two
# downscaling, error paths) together with the RGB565 the decoder must
# produce. pngtest.c decodes each one under ASan/UBSan and compares pixel for
# pixel. Inflate comes from upstream miniz 3.0.2, which has the same tinfl API
# as the copy in the ESP32 mask ROM.
#
#   firmware/test/pngdec/run.sh
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
MAIN="$HERE/../../main"
MINIZ_URL=https://github.com/richgel999/miniz/releases/download/3.0.2/miniz-3.0.2.zip
MINIZ_SHA256=ada38db0b703a56d3dd6d57bf84a9c5d664921d870d8fea4db153979fb5332c5

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

curl -fsSL -o "$WORK/miniz.zip" "$MINIZ_URL"
echo "$MINIZ_SHA256  $WORK/miniz.zip" | sha256sum -c --quiet
python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2], ["miniz.c", "miniz.h"])' \
    "$WORK/miniz.zip" "$WORK/miniz"

python3 -I "$HERE/gen_corpus.py" "$WORK/corpus"
cc -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter \
   -fsanitize=address,undefined -fno-sanitize-recover=all \
   -I"$MAIN" -I"$WORK/miniz" -o "$WORK/pngtest" \
   "$HERE/pngtest.c" "$MAIN/pngdec.c" "$WORK/miniz/miniz.c"
"$WORK/pngtest" "$WORK/corpus"
