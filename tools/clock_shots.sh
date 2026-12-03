#!/usr/bin/env bash
# Every clock screen as a PNG, from the QEMU build, in one go:
#   tools/clock_shots.sh [out_dir] [scale]
# Boots the emulated clock (flash image kept between runs, so wallpapers and
# settings are already there after the first time), loads the demo data
# (tools/demo_clock.py: New York, made-up music, notes, quotes), then pins each
# slide and grabs the panel. Pixel-exact 240x320, plus an upscaled copy
# (nearest neighbour, default 4x = 960x1280) for READMEs.
# First run on a fresh image: add --walls to upload ryo.jpg / ryo1.jpg.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/docs/screens/clock}
SCALE=${2:-4}
TOKEN=demo-token-screenshots
API=http://127.0.0.1:8266
mkdir -p "$OUT"
cd "$ROOT"

cmd() { curl -s -m10 -H "X-Auth-Token: $TOKEN" -H "Content-Type: application/json" -d "$1" "$API/cmd" >/dev/null; }
shot() {   # name [settle seconds]
    sleep "${2:-2.5}"
    python3 tools/qemu_ctl.py shot "$OUT/$1.png" >/dev/null
    ffmpeg -loglevel error -y -i "$OUT/$1.png" -vf "scale=iw*$SCALE:ih*$SCALE:flags=neighbor" "$OUT/$1@${SCALE}x.png"
    echo "  $1"
}

t0=$(date +%s)
if pgrep -x qemu-system-xte >/dev/null; then
    echo "emulated clock already running, waiting for it..."
elif ! curl -s -m2 "$API/health" | grep -q ok; then
    echo "booting the emulated clock..."
    setsid nohup tools/qemu.sh --graphics >/tmp/deskclock-qemu.run.log 2>&1 </dev/null &
    sleep 2
fi
until curl -s -m2 "$API/health" | grep -q ok; do sleep 1; done
until curl -s -m5 -H "X-Auth-Token: $TOKEN" "$API/status" | grep -q '"local_time":"20'; do sleep 1; done
# the boot screen stays up a while after the API answers: wait for a slide
until curl -s -m5 -H "X-Auth-Token: $TOKEN" "$API/status" | grep -q '"slide":[1-9]'; do sleep 1; done
sleep 12
echo "clock up after $(( $(date +%s) - t0 )) s"

WALLS=--skip-walls
[[ " $* " == *" --walls "* ]] && WALLS="--wall ryo.jpg --wall ryo1.jpg"
nix-shell -p "python3.withPackages(ps:[ps.pillow ps.numpy])" --run \
    "python3 tools/demo_clock.py --host 127.0.0.1 --token $TOKEN $WALLS" >/dev/null
echo "demo data loaded after $(( $(date +%s) - t0 )) s"

echo "capturing:"
for s in "1 clock" "2 weather" "3 music" "4 seismic" "5 system" "6 focus" "7 notifications" "9 note" "10 markets"; do
    set -- $s
    cmd "{\"screen\":$1}"
    if [ "$1" = 3 ]; then   # lyric lines are dropped off the music slide: send them now
        nix-shell -p "python3.withPackages(ps:[ps.pillow ps.numpy])" --run \
            "python3 tools/demo_clock.py --host 127.0.0.1 --token $TOKEN --music" >/dev/null
    fi
    shot "$(printf '%02d' "$1")-$2" 3
done
cmd '{"test_alert":true}';  shot 20-quake-alert 3;  cmd '{"dismiss":true}'
cmd '{"pair_screen":true}'; shot 21-pair-mode 3;    cmd '{"pair_screen":false}'
cmd '{"screen":0}'
echo "done in $(( $(date +%s) - t0 )) s -> $OUT"
