#!/usr/bin/env bash
# Regenerate the Metro (Zune) LVGL fonts.
# Latin text comes from Selawik (Microsoft, SIL OFL 1.1, Segoe-UI-metric-compatible);
# symbols Selawik lacks (♥ ♪) and Cyrillic come from DejaVu Sans as a merged fallback.
# Icon fonts (icon_24/icon_48) stay DejaVu and are not regenerated here.
set -euo pipefail
cd "$(dirname "$0")/.."
SEL=tools/fonts/selawik
DJV=/nix/store/s0v7cizdm8c5d3v1z9467lw33q1ksq44-dejavu-fonts-minimal-2.37/share/fonts/truetype/DejaVuSans.ttf
OUT=firmware/main/ui/fonts
CONV="npx -y lv_font_conv@1.5.3"
COMMON="--bpp 4 --format lvgl --no-compress --lv-include lvgl.h"

LATIN=0x20-0x7E,0xA1-0xFF,0x2013-0x2014,0x2022,0x2026   # ASCII + Latin-1 (á é ñ ¿ ¡ ü ç ß ...)
FALLBK=0x2665,0x266A,0x0410-0x044F,0x0401,0x0451,0x20AC,0x20B9,0x25B2,0x25BC   # Cyrillic, € ₹, market arrows

gen() { # name size latin-ttf [kerning]
  local name=$1 size=$2 ttf=$3
  $CONV $COMMON --size "$size" --lv-font-name "$name" \
    --font "$ttf" -r "$LATIN" --font "$DJV" -r "$FALLBK" -o "$OUT/$name.c"
}

# Big numerals: Selawik Light, tabular-ish digit set only.
$CONV $COMMON --no-kerning --size 96 --lv-font-name clock_96 --font $SEL/selawkl.ttf \
  -r 0x30-0x39,0x3A,0x2E,0x2D,0x20 -o $OUT/clock_96.c
$CONV $COMMON --no-kerning --size 48 --lv-font-name num_48 --font $SEL/selawkl.ttf \
  -r 0x30-0x39,0x2E,0x2D,0x2B,0xB0,0x25,0x2F,0x20,0x4D,0x2C -o $OUT/num_48.c
# Zune hub/pivot header: lowercase light, deliberately oversized and clipped.
$CONV $COMMON --size 44 --lv-font-name hub_44 --font $SEL/selawkl.ttf \
  -r 0x61-0x7A,0x20,0x21,0x27,0x2E -o $OUT/hub_44.c

gen title_24 24 $SEL/selawksb.ttf
gen body_18  18 $SEL/selawk.ttf
gen small_14 14 $SEL/selawk.ttf
gen tiny_12  12 $SEL/selawksb.ttf
# WP8 lock screen: day + date in Selawik Regular 26.
$CONV $COMMON --size 26 --lv-font-name date_26 --font $SEL/selawk.ttf -r 0x20-0x7E -o $OUT/date_26.c
# Icons (DejaVu): weather glyphs + heart, note, envelope for lock-screen counters.
$CONV $COMMON --no-kerning --size 24 --lv-font-name icon_24 --font "$DJV" \
  --symbols "☀☽☾☁☂☃⚡☔❄☈♥♪✉" -o $OUT/icon_24.c
echo done
