#!/usr/bin/env bash
# Wireless firmware update: reboot the clock into its updater (factory slot)
# and upload a clock build; the clock's screen shows the progress bar.
#   tools/ota.sh [firmware/build/deskclock.bin] [host]
# Token and host come from the desktop app's config unless DESKCLOCK_TOKEN /
# DESKCLOCK_HOST are set.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${1:-$ROOT/firmware/build/deskclock.bin}"
CFG="$HOME/.config/deskclock/desktop.json"
HOST="${2:-${DESKCLOCK_HOST:-$(python3 -c "import json;print(json.load(open('$CFG'))['host'])")}}"
TOKEN="${DESKCLOCK_TOKEN:-$(python3 -c "import json;print(json.load(open('$CFG'))['token'])")}"
URL="http://$HOST:8266"
[ -f "$BIN" ] || { echo "no such file: $BIN" >&2; exit 1; }

if ! curl -s -m 4 "$URL/health" | grep -q '"updater":true'; then
    echo "asking the clock to start its updater..."
    curl -s -m 8 -H "X-Auth-Token: $TOKEN" -H "Content-Type: application/json" \
        -d '{"update":true}' "$URL/cmd" || true
    echo
    for i in $(seq 1 60); do
        sleep 2
        curl -s -m 3 "$URL/health" | grep -q '"updater":true' && break
        [ "$i" = 60 ] && { echo "updater did not come up" >&2; exit 1; }
    done
fi
echo "uploading $(basename "$BIN") ($(stat -c %s "$BIN") bytes)"
curl --fail-with-body -m 300 -H "X-Auth-Token: $TOKEN" -H "Content-Type: application/octet-stream" \
    --data-binary "@$BIN" -# "$URL/ota" -o /dev/stderr
echo
echo "waiting for the clock to come back..."
for i in $(seq 1 60); do
    sleep 2
    if curl -s -m 3 -H "X-Auth-Token: $TOKEN" "$URL/status" | grep -q '"fw"'; then
        echo "clock is back"; exit 0
    fi
done
echo "clock did not answer within 2 minutes" >&2
exit 1
