#!/usr/bin/env bash
# Upload a file to gofile.io and print its download page.
#   tools/gofile_upload.sh [file]     default: the signed release APK
# Anyone with the link can download the file. Never upload secrets.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FILE="${1:-$ROOT/android/app/build/outputs/apk/release/app-release.apk}"
[ -f "$FILE" ] || { echo "no such file: $FILE" >&2; exit 1; }

RESP=$(curl -sS --fail --max-time 300 -A deskclock-uploader \
    -F "file=@$FILE" https://upload.gofile.io/uploadfile)

python3 -c '
import json, sys
r = json.loads(sys.argv[1])
if r.get("status") != "ok":
    sys.exit("upload failed: " + sys.argv[1])
print(r["data"]["downloadPage"])
' "$RESP"
