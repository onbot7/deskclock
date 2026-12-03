#!/usr/bin/env python3
"""Record the boot animation from the QEMU clock as a GIF.

    tools/boot_gif.py [out.gif] [--bg wallpaper|black|accent] [--scale 2] [--secs 6]

Sets the boot background, plays the boot screen (/cmd preview_boot) and grabs
the panel over one QEMU monitor connection as fast as it allows, then encodes
a GIF with ffmpeg (palette per GIF, frame times from the real capture times).
The clock must be running (tools/qemu.sh --graphics) with the demo token.
"""
import argparse
import json
import os
import shutil
import socket
import subprocess
import tempfile
import time
import urllib.request

MON = "/tmp/deskclock-qemu.mon"
API = "http://127.0.0.1:8266"
TOKEN = "demo-token-screenshots"


def post(path, body):
    r = urllib.request.Request(API + path, data=json.dumps(body).encode(), method="POST",
                               headers={"X-Auth-Token": TOKEN, "Content-Type": "application/json"})
    with urllib.request.urlopen(r, timeout=20) as f:
        return f.read()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default="docs/screens/clock/boot.gif")
    ap.add_argument("--bg", default="wallpaper")
    ap.add_argument("--scale", type=int, default=2)
    ap.add_argument("--secs", type=float, default=6.0)
    a = ap.parse_args()

    post("/config", {"boot_bg": a.bg})
    tmp = tempfile.mkdtemp(prefix="bootgif")
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(MON)
    s.settimeout(2)
    try:
        s.recv(65536)                      # monitor banner
    except socket.timeout:
        pass

    def grab(path):
        s.sendall(f"screendump {path}\n".encode())
        buf = b""
        while b"(qemu)" not in buf:        # prompt comes back once the dump is written
            buf += s.recv(65536)

    post("/cmd", {"preview_boot": True})
    t0 = time.time()
    frames = []
    while time.time() - t0 < a.secs:          # 25 fps: GIF frames can't be shorter
        t = time.time() - t0
        if frames and t - frames[-1][1] < 0.04:
            time.sleep(0.04 - (t - frames[-1][1]))
            continue
        p = os.path.join(tmp, f"f{len(frames):04d}.ppm")
        grab(p)
        frames.append((p, time.time() - t0))
    s.close()

    # concat list with real durations, so the GIF plays at the true speed
    lst = os.path.join(tmp, "list.txt")
    with open(lst, "w") as f:
        for i, (p, t) in enumerate(frames):
            nxt = frames[i + 1][1] if i + 1 < len(frames) else t + 0.5
            f.write(f"file '{p}'\nduration {max(0.02, nxt - t):.3f}\n")
        f.write(f"file '{frames[-1][0]}'\n")
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    vf = (f"scale=iw*{a.scale}:ih*{a.scale}:flags=neighbor,split[x][y];"
          f"[x]palettegen=stats_mode=diff[p];[y][p]paletteuse=dither=none")
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst,
                    "-filter_complex", vf, "-loop", "0", a.out], check=True)
    shutil.rmtree(tmp)
    fps = len(frames) / a.secs
    print(f"{a.out}: {len(frames)} frames, {fps:.1f} fps captured")


if __name__ == "__main__":
    main()
