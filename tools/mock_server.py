#!/usr/bin/env python3
"""
Mock Desk Clock device.

Implements the HTTP API from the plan (section 6) with fake data, so the
Android app can be developed and tested before the ESP32 firmware exists.

    python3 tools/mock_server.py            # listens on 0.0.0.0:8266
    python3 tools/mock_server.py --port 80  # if you want the default port

Then in the app: host = <your PC's LAN IP>, port = 8266, token = devtoken123
(The token is printed at startup.)

Endpoints
    GET  /health          no auth
    GET  /status
    GET  /config
    POST /config
    POST /notify
    POST /media
    POST /media/art
    POST /cmd
    POST /update          501 -- firmware lives on the real device
"""

from __future__ import annotations

import argparse
import json
import shutil
import socket
import subprocess
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

TOKEN = "devtoken123"

APK_PATH = (
    Path(__file__).resolve().parent.parent
    / "android/app/build/outputs/apk/debug/app-debug.apk"
)
ART_FILE = Path(__file__).resolve().parent / "mock_art.jpg"


def lan_ip() -> str:
    """Best-effort LAN address of the machine running the mock."""
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        sock.connect(("8.8.8.8", 80))
        return sock.getsockname()[0]
    except OSError:
        return "127.0.0.1"
    finally:
        sock.close()


def qrencode_png(payload: str) -> bytes | None:
    """Render a QR with the qrencode CLI if it is installed."""
    binary = shutil.which("qrencode")
    if binary is None:
        return None
    try:
        result = subprocess.run(
            [binary, "-t", "PNG", "-s", "8", "-m", "2", "-l", "M", "-o", "-", payload],
            capture_output=True,
            timeout=5,
            check=False,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    if result.returncode != 0 or not result.stdout:
        return None
    return result.stdout


def qrencode_ansi(payload: str) -> str | None:
    binary = shutil.which("qrencode")
    if binary is None:
        return None
    try:
        result = subprocess.run(
            [binary, "-t", "ANSIUTF8", "-m", "1", "-o", "-", payload],
            capture_output=True,
            timeout=5,
            check=False,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    if result.returncode != 0:
        return None
    return result.stdout.decode("utf-8", "replace")


def save_art(raw: bytes) -> None:
    """Keep the last uploaded art across mock restarts."""
    try:
        ART_FILE.write_bytes(raw)
    except OSError:
        pass


def load_art() -> None:
    try:
        if ART_FILE.exists():
            STATE["art_bytes"] = ART_FILE.read_bytes()
            STATE["art_id"] = "restored"
    except OSError:
        pass


def pairing_payload(host: str, port: int) -> str:
    return json.dumps(
        {"h": "deskclock.local", "ip": host, "t": TOKEN, "p": port},
        separators=(",", ":"),
    )


LANDING = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Desk Clock — mock device</title>
<style>
  :root { color-scheme: dark; }
  * { box-sizing: border-box; }
  body {
    margin: 0; padding: 28px 18px 60px;
    background: #08080a; color: #ededf0;
    font: 15px/1.5 ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
  }
  main { max-width: 720px; margin: 0 auto; }
  h1 { font-size: 26px; margin: 0 0 4px; letter-spacing: -0.4px; }
  .sub { color: #9a9aa4; margin: 0 0 24px; }
  .card {
    background: #121215; border: 1px solid #26262d; border-radius: 18px;
    padding: 20px; margin-bottom: 14px;
  }
  .label { color: #6b6b75; font-size: 11px; letter-spacing: .8px; text-transform: uppercase; }
  .qr { display: block; width: 260px; max-width: 100%; margin: 14px auto 6px; image-rendering: pixelated; }
  table { width: 100%; border-collapse: collapse; margin-top: 10px; }
  td { padding: 7px 0; border-bottom: 1px solid #1d1d22; }
  td:first-child { color: #9a9aa4; width: 34%; }
  code { font: 13px ui-monospace, SFMono-Regular, Menlo, monospace; color: #ffd166; word-break: break-all; }
  .row { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 12px; }
  button, .btn {
    appearance: none; border: 0; border-radius: 999px; padding: 11px 18px;
    font: inherit; font-weight: 600; cursor: pointer; text-decoration: none;
    background: #ffb300; color: #08080a; display: inline-block;
  }
  button.ghost { background: #26262d; color: #ededf0; }
  .muted { color: #6b6b75; font-size: 13px; }
  .warn { color: #ffa726; font-size: 13px; }
  pre { background: #08080a; border: 1px solid #1d1d22; border-radius: 12px;
        padding: 12px; overflow: auto; font-size: 12px; color: #9a9aa4; max-height: 220px; }
  .ok { color: #4caf50; }
</style>
</head>
<body>
<main>
  <h1>Desk Clock <span class="muted">mock device</span></h1>
  <p class="sub">Not the ESP32. Same HTTP API, fake data — enough to test the app end to end.</p>

  <div class="card">
    <div class="label">Pair the app</div>
    __QR_BLOCK__
    <p class="muted" style="text-align:center;margin:6px 0 0">
      Open the app → Scan QR code. Or type the values below.
    </p>
    <table>
      <tr><td>Host</td><td><code>__HOST__</code></td></tr>
      <tr><td>Port</td><td><code>__PORT__</code></td></tr>
      <tr><td>Token</td><td><code>__TOKEN__</code></td></tr>
    </table>
    <div class="row">__APK_BLOCK__</div>
  </div>

  <div class="card">
    <div class="label">Poke the device</div>
    <div class="row">
      <button onclick="sendCmd({test_alert:'nearby'})">Test quake alert</button>
      <button class="ghost" onclick="play(true)">Simulate playing</button>
      <button class="ghost" onclick="play(false)">Stop playback</button>
      <button class="ghost" onclick="notify()">Send notification</button>
    </div>
    <p class="muted" id="flash" style="margin:12px 0 0">&nbsp;</p>
  </div>

  <div class="card">
    <div class="label">Live /status</div>
    <pre id="status">loading…</pre>
  </div>
</main>
<script>
const TOKEN = "__TOKEN__";
const flashEl = document.getElementById('flash');
function flash(msg) { flashEl.textContent = msg; setTimeout(() => { flashEl.innerHTML = '&nbsp;'; }, 2500); }
async function post(path, body) {
  const res = await fetch(path, {
    method: 'POST',
    headers: { 'X-Auth-Token': TOKEN, 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  flash(res.ok ? 'Sent to mock device' : ('Failed: HTTP ' + res.status));
}
function sendCmd(body) { post('/cmd', body); }
function play(playing) {
  post('/media', {
    source: 'APP', playing, title: 'Война', artist: 'Кино', album: 'Группа крови',
    duration_ms: 255000, position_ms: 102000, rate: 1, art_id: 'kino-gruppa-krovi',
  });
}
function notify() {
  post('/notify', {
    app: 'Messages', title: 'Mock message',
    text: 'This notification came from the mock server',
    ts: Math.floor(Date.now() / 1000),
  });
}
async function refresh() {
  try {
    const res = await fetch('/status', { headers: { 'X-Auth-Token': TOKEN } });
    const data = await res.json();
    const m = data.media || {};
    document.getElementById('status').textContent =
      'state      ' + data.state + '\\n' +
      'slide      ' + data.slide + ' · ' + data.slide_name + '\\n' +
      'ssid       ' + data.ssid + ' (' + data.rssi + ' dBm)\\n' +
      'heap       ' + Math.round(data.heap_free / 1024) + ' KB free, ' +
                    Math.round(data.heap_largest / 1024) + ' KB largest\\n' +
      'playing    ' + (m.playing ? m.title + ' — ' + m.artist : 'nothing') + '\\n' +
      'quake      ' + (data.quake ? 'M' + data.quake.mag + ' ' + data.quake.place : 'none');
  } catch (e) {
    document.getElementById('status').textContent = 'unreachable: ' + e;
  }
}
refresh();
setInterval(refresh, 2000);
</script>
</body>
</html>
"""



STATE_LOCK = threading.Lock()

STATE = {
    "boot": time.time(),
    "fw": "1.2.0-dev",
    "ssid": "HomeNet",
    "ip": "192.168.1.42",
    "rssi": -48,
    "state": "ONLINE",
    "slide": 1,
    "slide_name": "Clock",
    "last_notify_ts": None,
    "last_art_ts": None,
    "art_bytes": None,
    "art_id": None,
    "notifications": [],
    "media": {
        "source": "APP",
        "playing": True,
        "title": "\u0412\u043e\u0439\u043d\u0430",
        "artist": "\u041a\u0438\u043d\u043e",
        "album": "\u0413\u0440\u0443\u043f\u043f\u0430 \u043a\u0440\u043e\u0432\u0438",
        "duration_ms": 255000,
        "position_ms": 102000,
        "rate": 1.0,
        "loved": True,
        "plays": 19,
        "art_id": "kino-gruppa-krovi",
    },
    "weather": {
        "temp_c": 22.2,
        "feels_c": 26.1,
        "humidity": 97,
        "wind_kmh": 5.0,
        "pressure_hpa": 1014.7,
        "code": 0,
        "is_day": 0,
        "uv": 5.7,
        "aqi": 86,
        "aqi_band": "Moderate",
        "sunrise": "05:55",
        "sunset": "16:49",
    },
    "quake": {
        "id": "us6000ucrp",
        "mag": 5.1,
        "place": "45 km SE of \u00dcr\u00fcmqi, China",
        "distance_km": 2140,
        "depth_km": 10.0,
        "est_mmi": 2,
        "mmi": None,
        "age_s": 840,
    },
    "config": {
        "slide_order": [1, 2, 3, 4],
        "slide_enabled": [1, 2, 3, 4],
        "slide_dwell_s": {"1": 15, "2": 6, "3": 5, "4": 5},
        "led_mode": "rainbow",
        "led_palette": "default",
        "led_speed": 128,
        "led_intensity": 128,
        "quiet_start": "23:00",
        "quiet_end": "07:00",
        "near_radius_km": 300,
        "near_min_mag": 3.5,
        "global_min_mag": 6.0,
        "accent": "#EC008C",
        "boot_led": "comet",
    },
}

SLIDE_NAMES = {1: "Clock", 2: "Weather", 3: "Now playing", 4: "Last quake"}


def uptime_s() -> int:
    return int(time.time() - STATE["boot"])


def status_payload() -> dict:
    with STATE_LOCK:
        # advance the fake playback position
        media = dict(STATE["media"])
        if media["playing"]:
            media["position_ms"] = min(
                media["duration_ms"],
                media["position_ms"] + 5000,
            )
            STATE["media"]["position_ms"] = media["position_ms"]

        quake = STATE["quake"]
        if quake:
            quake = dict(quake)
            quake["age_s"] = quake["age_s"] + 1

        return {
            "fw": STATE["fw"],
            "uptime_s": uptime_s(),
            "heap_free": 145_216,
            "heap_largest": 72_448,
            "rssi": STATE["rssi"],
            "ip": STATE["ip"],
            "ssid": STATE["ssid"],
            "state": STATE["state"],
            "slide": STATE["slide"],
            "slide_name": SLIDE_NAMES.get(STATE["slide"], "?"),
            "last_notify_ts": STATE["last_notify_ts"],
            "last_art_ts": STATE["last_art_ts"],
            "media": media,
            "weather": dict(STATE["weather"]),
            "quake": quake,
            "ota": {"state": "IDLE"},
        }


class Handler(BaseHTTPRequestHandler):
    server_version = "MockDeskClock/0.1"

    # ---------- helpers ----------

    def _json(self, code: int, obj: dict) -> None:
        body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _body(self) -> bytes:
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else b""

    def _json_body(self) -> dict:
        raw = self._body()
        if not raw:
            return {}
        try:
            return json.loads(raw.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return {}

    def _authorised(self) -> bool:
        return self.headers.get("X-Auth-Token") == TOKEN

    def _deny(self) -> None:
        self._json(401, {"error": "unauthorised"})

    # ---------- pairing helpers ----------

    def _request_host(self) -> str:
        host = self.headers.get("Host", "")
        return host.split(":")[0] or "127.0.0.1"

    def _port(self) -> int:
        # Trust the Host header: direct LAN visits carry ":8266", while a
        # reverse tunnel (localhost.run) has no port and is reached on 80.
        host_header = self.headers.get("Host", "")
        if host_header:
            if ":" in host_header:
                tail = host_header.rsplit(":", 1)[1]
                if tail.isdigit():
                    return int(tail)
            return 80
        try:
            return int(self.server.server_address[1])
        except (IndexError, TypeError, ValueError):
            return 8266

    def _landing(self) -> None:
        host = self._request_host()
        port = self._port()
        payload = pairing_payload(host, port)

        if shutil.which("qrencode"):
            qr_block = '<img class="qr" src="/qr.png" alt="Pairing QR code">'
        else:
            qr_block = (
                '<div class="warn">qrencode is not installed, so no QR image. '
                "Use the values below, or install it with "
                "<code>nix shell nixpkgs#qrencode</code>.</div>"
            )

        if APK_PATH.exists():
            apk_block = '<a class="btn" href="/app.apk">Download app-debug.apk</a>'
        else:
            apk_block = (
                '<div class="muted">APK not built yet — run '
                "<code>cd android &amp;&amp; ./gradlew :app:assembleDebug</code></div>"
            )

        html = (
            LANDING
            .replace("__HOST__", host)
            .replace("__PORT__", str(port))
            .replace("__TOKEN__", TOKEN)
            .replace("__PAYLOAD__", payload)
            .replace("__QR_BLOCK__", qr_block)
            .replace("__APK_BLOCK__", apk_block)
        )
        body = html.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _qr(self) -> None:
        payload = pairing_payload(self._request_host(), self._port())
        png = qrencode_png(payload)
        if png is None:
            self._json(
                503,
                {
                    "error": "qrencode not installed",
                    "payload": payload,
                    "hint": "nix shell nixpkgs#qrencode",
                },
            )
            return
        self.send_response(200)
        self.send_header("Content-Type", "image/png")
        self.send_header("Content-Length", str(len(png)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(png)

    def _art(self) -> None:
        with STATE_LOCK:
            art = STATE["art_bytes"]
            art_id = STATE["art_id"]
        if not art:
            self._json(404, {"error": "no album art uploaded yet"})
            return
        self.send_response(200)
        self.send_header("Content-Type", "image/jpeg")
        self.send_header("Content-Length", str(len(art)))
        self.send_header("X-Art-Id", art_id or "")
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(art)

    def _emulator(self) -> None:
        path = Path(__file__).resolve().parent / "display-emulator.html"
        if not path.exists():
            self._json(404, {"error": "display-emulator.html not found"})
            return
        body = path.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def _apk(self) -> None:
        if not APK_PATH.exists():
            self._json(404, {"error": "APK not built yet", "expected": str(APK_PATH)})
            return
        data = APK_PATH.read_bytes()
        self.send_response(200)
        self.send_header("Content-Type", "application/vnd.android.package-archive")
        self.send_header(
            "Content-Disposition",
            'attachment; filename="deskclock-debug.apk"',
        )
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, fmt, *args):  # quieter logs
        print(f"  {self.address_string()} {fmt % args}")

    # ---------- verbs ----------

    def do_GET(self) -> None:
        path = urlparse(self.path).path

        if path == "/health":
            self._json(200, {"ok": True})
            return

        # Unauthenticated: everything you need before pairing.
        if path == "/":
            self._landing()
            return
        if path == "/qr.png":
            self._qr()
            return
        if path == "/app.apk":
            self._apk()
            return
        if path == "/emulator":
            self._emulator()
            return
        if path == "/art.jpg":
            self._art()
            return
        if path == "/favicon.ico":
            # Browsers request this unconditionally; an auth error here just
            # pollutes the console with a fake "unauthorised" message.
            self.send_response(204)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        if not self._authorised():
            self._deny()
            return

        if path == "/status":
            self._json(200, status_payload())
        elif path == "/config":
            with STATE_LOCK:
                self._json(200, dict(STATE["config"]))
        else:
            self._json(404, {"error": "not found"})

    def do_POST(self) -> None:
        path = urlparse(self.path).path

        if not self._authorised():
            self._deny()
            return

        if path == "/notify":
            body = self._json_body()
            with STATE_LOCK:
                STATE["last_notify_ts"] = int(time.time())
                STATE["notifications"].append(
                    {
                        "app": body.get("app", "?"),
                        "title": body.get("title", ""),
                        "text": body.get("text", ""),
                        "ts": body.get("ts", int(time.time())),
                    }
                )
                STATE["notifications"] = STATE["notifications"][-5:]
            print(f"  notify: {body.get('app')} :: {body.get('title')} -- {body.get('text')}")
            self._json(202, {"ok": True})

        elif path == "/media":
            body = self._json_body()
            with STATE_LOCK:
                m = STATE["media"]
                for k in (
                    "source", "playing", "title", "artist", "album",
                    "duration_ms", "position_ms", "rate", "loved", "plays", "art_id",
                ):
                    if k in body:
                        m[k] = body[k]
                STATE["slide"] = 3
                STATE["slide_name"] = SLIDE_NAMES[3]
            print(
                f"  media: {body.get('source')} playing={body.get('playing')} "
                f"{body.get('artist')} - {body.get('title')} art={body.get('art_id')}"
            )
            self._json(200, {"ok": True})

        elif path == "/media/art":
            raw = self._body()
            art_id = self.headers.get("X-Art-Id", "unknown")
            with STATE_LOCK:
                STATE["last_art_ts"] = int(time.time())
                STATE["media"]["art_id"] = art_id
                STATE["art_bytes"] = raw
                STATE["art_id"] = art_id
            save_art(raw)
            print(f"  art: {len(raw)} bytes, id={art_id}")
            self._json(201, {"ok": True, "bytes": len(raw)})

        elif path == "/config":
            body = self._json_body()
            with STATE_LOCK:
                for k in (
                    "slide_order", "slide_enabled", "slide_dwell_s",
                    "led_mode", "led_palette", "led_speed", "led_intensity",
                    "quiet_start", "quiet_end", "near_radius_km",
                    "near_min_mag", "global_min_mag", "accent", "boot_led",
                ):
                    if k in body:
                        STATE["config"][k] = body[k]
                # apply slide changes to the visible state
                if "slide_order" in body and body["slide_order"]:
                    STATE["slide"] = int(body["slide_order"][0])
                    STATE["slide_name"] = SLIDE_NAMES.get(STATE["slide"], "?")
            print(f"  config: {list(body.keys())}")
            self._json(200, {"ok": True})

        elif path == "/cmd":
            body = self._json_body()
            with STATE_LOCK:
                if "screen" in body:
                    n = int(body["screen"])
                    if 1 <= n <= 12:
                        STATE["slide"] = n
                        STATE["slide_name"] = SLIDE_NAMES.get(n, f"Slide {n}")
                if body.get("test_alert"):
                    STATE["quake"] = dict(STATE["quake"] or {})
                    STATE["quake"].update(
                        {
                            "id": "test",
                            "mag": 4.8,
                            "place": "Test alert, Queens",
                            "distance_km": 42,
                            "depth_km": 8.0,
                            "est_mmi": 5,
                            "mmi": None,
                            "age_s": 0,
                        }
                    )
            print(f"  cmd: {body}")
            self._json(200, {"ok": True})

        elif path == "/update":
            self._json(501, {"error": "firmware update lives on the real device"})

        else:
            self._json(404, {"error": "not found"})


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8266)
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument(
        "--qr",
        action="store_true",
        help="print the pairing QR in the terminal (needs qrencode)",
    )
    args = ap.parse_args()

    load_art()
    server = ThreadingHTTPServer((args.host, args.port), Handler)
    address = lan_ip()
    payload = pairing_payload(address, args.port)

    print()
    print("  Mock Desk Clock")
    print(f"  listening    http://{args.host}:{args.port}")
    print(f"  open this    http://{address}:{args.port}/")
    print(f"  token        {TOKEN}")
    print(f"  apk          {'ready at /app.apk' if APK_PATH.exists() else 'not built yet'}")
    print(f"  qrencode     {'found' if shutil.which('qrencode') else 'missing (no QR image)'}")
    print()
    print("  Open the URL above on your computer, then scan the QR with the app.")
    print("  The phone must be on the same network as this machine.")
    print()

    if args.qr:
        ansi = qrencode_ansi(payload)
        if ansi:
            print(ansi)
        else:
            print("  qrencode not installed — payload is:")
            print(f"  {payload}")
            print()

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n  bye")
        server.shutdown()


if __name__ == "__main__":
    main()
