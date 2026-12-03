#!/usr/bin/env bash
# Local fixes to ESP-IDF v5.5.6 (IDF_PATH, default ~/esp/esp-idf). Idempotent.
#   0001: spi_bus_lock bg_exit_core re-read lock->acquiring_dev after a task
#         on the other core cleared it -> LoadProhibited in resume_dev_in_isr
#         (crash dump 2026-11-30). Backport of upstream master, which reads
#         the owner once and resumes the chosen device.
set -euo pipefail
IDF="${IDF_PATH:-$HOME/esp/esp-idf}"
HERE="$(cd "$(dirname "$0")" && pwd)"
for p in "$HERE"/*.patch; do
    if git -C "$IDF" apply --reverse --check "$p" 2>/dev/null; then
        echo "already applied: $(basename "$p")"
    else
        git -C "$IDF" apply "$p" && echo "applied: $(basename "$p")"
    fi
done
