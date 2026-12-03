#!/usr/bin/env bash
# Build the release firmware into dist/:
#   deskclock-full.bin   whole flash image for a new clock (write at 0x0)
#   deskclock-ota.bin    clock firmware for updates (app, tools/ota.sh)
#   updater.bin          the updater (factory slot), for reference
#   SHA256SUMS
# Builds without sdkconfig.secrets, then refuses to finish if any local secret
# value (Wi-Fi, token, Last.fm, home location) is found in the output.
#
#   tools/release.sh            (ESP-IDF from $IDF_PATH or ~/esp/esp-idf)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="$ROOT/firmware"
DIST="$ROOT/dist"

if ! command -v idf.py >/dev/null 2>&1; then
    . "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
fi
"$FW/idf-patches/apply.sh"

VER="$(cat "$FW/version.txt")"
echo "== desk clock $VER"

build() {   # dir builddir defaults
    (cd "$1" && idf.py -B "$2" -D SDKCONFIG="$2/sdkconfig" -D "SDKCONFIG_DEFAULTS=$3" build >"$2.log" 2>&1) || {
        tail -30 "$2.log"; echo "build failed: $1 (log: $2.log)" >&2; exit 1; }
}
rm -rf "$FW/build-release" "$FW/updater/build-release"
echo "-- clock"
build "$FW" "$FW/build-release" "sdkconfig.defaults;sdkconfig.release.defaults"
echo "-- updater"
build "$FW/updater" "$FW/updater/build-release" "sdkconfig.defaults;../sdkconfig.release.defaults"

CB="$FW/build-release"
UB="$FW/updater/build-release"
for b in "$CB/deskclock.bin" "$UB/updater.bin"; do
    v="$(python3 -c "import sys;b=open(sys.argv[1],'rb').read();print(b[0x30:0x50].split(b'\0')[0].decode())" "$b")"
    [ "$v" = "$VER" ] || { echo "$b reports version '$v', expected $VER" >&2; exit 1; }
done

mkdir -p "$DIST"
rm -f "$DIST"/*.bin "$DIST/SHA256SUMS"

# otadata selecting ota_0 (the clock): entry {seq=1, label, state=VALID, crc}
python3 - "$DIST/otadata.bin" <<'PY'
import binascii, struct, sys
seq = 1
crc = binascii.crc32(struct.pack("<I", seq), 0xFFFFFFFF) & 0xFFFFFFFF
entry = struct.pack("<I20sII", seq, b"\xff" * 20, 2, crc)     # 2 = ESP_OTA_IMG_VALID
sector = entry + b"\xff" * (0x1000 - len(entry))
open(sys.argv[1], "wb").write(sector + b"\xff" * 0x1000)
PY

# same flash header as the build (DIO in the header; the bootloader turns QIO on)
read -r -a HDR < <(head -1 "$CB/flash_args")
python -m esptool --chip esp32 merge_bin -o "$DIST/deskclock-full.bin" "${HDR[@]}" \
    0x1000 "$CB/bootloader/bootloader.bin" \
    0x8000 "$CB/partition_table/partition-table.bin" \
    0xF000 "$DIST/otadata.bin" \
    0x20000 "$UB/updater.bin" \
    0xE0000 "$CB/deskclock.bin" >/dev/null
rm "$DIST/otadata.bin"
cp "$CB/deskclock.bin" "$DIST/deskclock-ota.bin"
# keep the exact ELF of every release: a crash dump only decodes against it
mkdir -p "$FW/elf-archive"
cp "$CB/deskclock.elf" "$FW/elf-archive/deskclock-$VER-$(sha256sum "$CB/deskclock.elf" | cut -c1-9).elf"
cp "$UB/updater.bin" "$DIST/updater.bin"

# ---- secrets gate -----------------------------------------------------------
SECRETS="$FW/sdkconfig.secrets"
if [ -f "$SECRETS" ]; then
    (cd "$ROOT" && python3 - "$SECRETS" "$DIST"/*.bin "$CB/deskclock.elf" "$UB/updater.elf" <<'PY'
import re, sys
vals = []
for line in open(sys.argv[1]):
    m = re.match(r'\s*(CONFIG_\w+)="(.*)"\s*$', line)
    if m and len(m.group(2)) >= 4:
        vals.append((m.group(1), m.group(2)))
import subprocess
def public(v):   # already in the tracked source (e.g. the maker's handle): not a secret
    return subprocess.run(["git", "grep", "-qF", v], capture_output=True).returncode == 0
bad = 0
for f in sys.argv[2:]:
    data = open(f, "rb").read()
    for k, v in vals:
        if v.encode() in data:
            if public(v):
                print(f"note: {k} appears in {f.split('/')[-1]}, but it's already public in the source")
            else:
                print(f"SECRET FOUND in {f}: {k} ({len(v)} chars)")
                bad += 1
if bad:
    sys.exit(1)
print(f"secrets gate: {len(vals)} local values checked, none in the release files")
PY
    )
else
    echo "secrets gate: no sdkconfig.secrets here, nothing to compare"
fi

(cd "$DIST" && sha256sum *.bin > SHA256SUMS)

# the browser flasher (docs/flasher, GitHub Pages) serves its own copy:
# same image, manifest version in step with it
cp "$DIST/deskclock-full.bin" "$ROOT/docs/flasher/deskclock-full.bin"
python3 - "$ROOT/docs/flasher/manifest.json" "$VER" <<'PY'
import json, sys
p, ver = sys.argv[1], sys.argv[2]
m = json.load(open(p))
m["version"] = ver
open(p, "w").write(json.dumps(m, indent=2) + "\n")
PY
echo "flasher: docs/flasher updated to $VER (commit it with the release)"
echo "== dist/"
ls -l "$DIST"
