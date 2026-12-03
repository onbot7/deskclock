#!/usr/bin/env python3
"""Control the headless desk-clock QEMU instance.

    qemu_ctl.py shot [out.png]   grab the virtual RGB panel
    qemu_ctl.py cmd "info ..."  send a QEMU monitor command
    qemu_ctl.py log [n]          show the last n lines of the serial log
"""
import os
import socket
import subprocess
import sys
import time

MON = "/tmp/deskclock-qemu.mon"
SERIAL = "/tmp/deskclock-qemu.serial"
PPM = "/tmp/deskclock-qemu.ppm"


def monitor(cmd, timeout=5):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    s.connect(MON)
    s.sendall((cmd + "\n").encode())
    time.sleep(0.6)
    out = b""
    while True:
        try:
            part = s.recv(65536)
        except socket.timeout:
            break
        if not part:
            break
        out += part
    s.close()
    return out.decode(errors="replace")


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    action = sys.argv[1]
    if action == "cmd":
        print(monitor(" ".join(sys.argv[2:])))
    elif action == "log":
        n = int(sys.argv[2]) if len(sys.argv) > 2 else 60
        with open(SERIAL, errors="replace") as f:
            lines = f.readlines()
        print("".join(lines[-n:]), end="")
    elif action == "shot":
        out = sys.argv[2] if len(sys.argv) > 2 else "/tmp/deskclock-qemu.png"
        if os.path.exists(PPM):
            os.unlink(PPM)
        reply = monitor(f"screendump {PPM}")
        if not os.path.exists(PPM):
            print("screendump failed:", reply)
            return 1
        subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-i", PPM, out], check=True)
        print(out)
    else:
        print(__doc__)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
