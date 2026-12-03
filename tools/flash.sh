#!/usr/bin/env bash
# Flash over USB serial.
#   tools/flash.sh [/dev/ttyUSB0]
set -euo pipefail

PORT="${1:-/dev/ttyUSB0}"
FW="$(cd "$(dirname "$0")/.." && pwd)/firmware"

. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null

cd "$FW"
idf.py -p "$PORT" flash monitor
