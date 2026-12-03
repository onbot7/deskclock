#!/usr/bin/env python3
"""Smoke test for the mock device. Runs the server in a thread, exercises the
API, and exits non-zero on failure.

    python3 tools/test_mock.py
"""

from __future__ import annotations

import json
import threading
import urllib.error
import urllib.request

import mock_server as m

PORT = 8271
BASE = f"http://127.0.0.1:{PORT}"
TOKEN = m.TOKEN

failures: list[str] = []


def call(path: str, method: str = "GET", body: dict | None = None, auth: bool = True):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(BASE + path, data=data, method=method)
    if auth:
        req.add_header("X-Auth-Token", TOKEN)
    if data is not None:
        req.add_header("Content-Type", "application/json")
    with urllib.request.urlopen(req, timeout=5) as resp:
        return resp.status, json.loads(resp.read().decode())


def check(name: str, condition: bool, detail: str = "") -> None:
    if condition:
        print(f"  ok   {name}")
    else:
        print(f"  FAIL {name} {detail}")
        failures.append(name)


def main() -> int:
    server = m.ThreadingHTTPServer(("127.0.0.1", PORT), m.Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()

    try:
        status, body = call("/health", auth=False)
        check("health", status == 200 and body.get("ok") is True, str(body))

        try:
            call("/status", auth=False)
            check("auth required", False, "expected 401")
        except urllib.error.HTTPError as e:
            check("auth required", e.code == 401)

        status, st = call("/status")
        check("status", status == 200 and "media" in st and "weather" in st, str(st)[:120])
        check("status has quake", st.get("quake") is not None)
        check("status has config-independent fields", st.get("slide") == 1)

        status, cfg = call("/config")
        check("config", status == 200 and cfg.get("led_mode") == "rainbow", str(cfg)[:120])

        status, _ = call(
            "/media",
            "POST",
            {"playing": True, "title": "Test", "artist": "A", "duration_ms": 1000, "position_ms": 10},
        )
        check("post media", status == 200)

        status, _ = call("/notify", "POST", {"app": "Messages", "title": "hi", "text": "there", "ts": 1})
        check("post notify", status == 202)

        status, _ = call(
            "/config",
            "POST",
            {"led_mode": "chase", "slide_order": [2, 1, 3, 4], "slide_dwell_s": {"1": 20}},
        )
        check("post config", status == 200)
        status, cfg = call("/config")
        check("config persisted", cfg.get("led_mode") == "chase")
        check("slide order persisted", cfg.get("slide_order") == [2, 1, 3, 4])

        status, _ = call("/cmd", "POST", {"test_alert": "nearby"})
        check("cmd test alert", status == 200)
        status, st = call("/status")
        check("test alert applied", st.get("quake", {}).get("id") == "test")

        try:
            call("/update", "POST", {})
            check("update is 501", False)
        except urllib.error.HTTPError as e:
            check("update is 501", e.code == 501)

        try:
            call("/nope")
            check("404", False)
        except urllib.error.HTTPError as e:
            check("404", e.code == 404)
    finally:
        server.shutdown()

    print()
    if failures:
        print(f"{len(failures)} failure(s): {', '.join(failures)}")
        return 1
    print("all checks passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
