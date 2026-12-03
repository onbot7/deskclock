#!/usr/bin/env bash
# Run the QEMU emulation build of the desk clock.
#
#   tools/qemu.sh              headless, monitor on /tmp/deskclock-qemu.mon,
#                              serial on /tmp/deskclock-qemu.serial,
#                              HTTP API forwarded to 0.0.0.0:8266 so a phone on
#                              the LAN can pair with the emulator
#   tools/qemu.sh --graphics   also open the SDL window with the 240x320 panel
#                              (offscreen when there is no DISPLAY)
#
# Stop with Ctrl-C. Screenshots: tools/qemu_ctl.py shot /tmp/clock.png
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
FW="$ROOT/firmware"
BUILD="$FW/build-qemu"

if ! command -v idf.py >/dev/null 2>&1; then
    . "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null 2>&1
fi
QEMU=$(command -v qemu-system-xtensa || true)
if [ -z "$QEMU" ]; then
    QEMU=$(ls -d "${IDF_TOOLS_PATH:-$HOME/.espressif}"/tools/qemu-xtensa/*/qemu/bin/qemu-system-xtensa \
           2>/dev/null | tail -n 1)
fi

if [ ! -x "$QEMU" ]; then
    echo "qemu-xtensa not installed: python \$IDF_PATH/tools/idf_tools.py install qemu-xtensa" >&2
    exit 1
fi
if [ ! -f "$BUILD/deskclock.bin" ]; then
    echo "QEMU build missing; build it first (see CONTEXT.md §11)" >&2
    exit 1
fi

# Flash image: built once, then kept between runs so NVS, LittleFS and the
# wallpapers survive (no reformat, no re-upload of demo data). A newer build
# only rewrites the app region. --fresh starts over with a blank image.
# The clock lives in ota_0 (0xE0000) like on the real board: flash_args puts
# it in the factory slot, which only fits the updater. With otadata blank the
# bootloader finds the empty factory slot and falls through to ota_0.
cd "$BUILD"
if [[ " ${*} " == *" --fresh "* ]]; then rm -f qemu_flash.bin; fi
if [ ! -f qemu_flash.bin ]; then
    sed -e 's/^0x20000 deskclock.bin$/0xe0000 deskclock.bin/' \
        -e '/ota_data_initial.bin/d' flash_args > qemu_flash_args
    python -m esptool --chip=esp32 merge_bin --output=qemu_flash.bin \
        --fill-flash-size=4MB @qemu_flash_args >/dev/null
    echo "new flash image (blank settings and storage)"
elif [ deskclock.bin -nt qemu_flash.bin ] || [ bootloader/bootloader.bin -nt qemu_flash.bin ]; then
    # app slot is 0x190000: clear it, then write the new app; data partitions untouched
    dd if=/dev/zero of=qemu_flash.bin bs=4096 seek=$((0xE0000 / 4096)) count=$((0x190000 / 4096)) conv=notrunc status=none
    dd if=deskclock.bin of=qemu_flash.bin bs=4096 seek=$((0xE0000 / 4096)) conv=notrunc status=none
    dd if=bootloader/bootloader.bin of=qemu_flash.bin bs=4096 seek=1 conv=notrunc status=none
    echo "updated the app in the kept flash image (settings and storage kept)"
fi
if [ ! -f qemu_efuse.bin ]; then
    # Same blob idf.py qemu writes for esp32 (chip revision 3).
    python -c 'import sys; sys.stdout.buffer.write(bytes.fromhex("00" * 13 + "80" + "00" * 8 + "10" + "00" * 101))' \
        > qemu_efuse.bin
fi

QARGS=(
    -M esp32 -m 4M
    -drive file=qemu_flash.bin,if=mtd,format=raw
    -drive file=qemu_efuse.bin,if=none,format=raw,id=efuse
    -global driver=nvram.esp32.efuse,property=drive,value=efuse
    -global driver=timer.esp32.timg,property=wdt_disable,value=true
    -nic user,model=open_eth,hostfwd=tcp:0.0.0.0:8266-:8266
    -serial "file:/tmp/deskclock-qemu.serial"
    -monitor "unix:/tmp/deskclock-qemu.mon,server,nowait"
)

if [[ " ${*} " == *" --graphics "* ]]; then
    if [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        # No desktop: render offscreen. The SDL refresh still drives the RGB
        # panel, so qemu_ctl.py shot works. Headless (-display none) frames
        # go stale, so always use SDL when taking screenshots.
        export SDL_VIDEODRIVER=offscreen
    fi
    QARGS+=(-display sdl)
else
    QARGS+=(-display none)
fi

rm -f /tmp/deskclock-qemu.mon /tmp/deskclock-qemu.serial
echo "QEMU starting. Serial: /tmp/deskclock-qemu.serial"
echo "API: http://$(hostname -I | awk '{print $1}'):8266 (token devtoken123)  Monitor: /tmp/deskclock-qemu.mon"
exec "$QEMU" "${QARGS[@]}"
