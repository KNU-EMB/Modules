#!/bin/bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
LOADED=0

if [[ $EUID -ne 0 ]]; then
    echo "Run with sudo: sudo bash $0" >&2
    exit 1
fi

if [[ -d /sys/module/button ]]; then
    echo "button is already loaded. Unload it before running this check." >&2
    exit 1
fi

cleanup() {
    local rc=$?
    trap - EXIT
    if (( LOADED )); then
        if ! rmmod button; then
            rc=1
        fi
    fi
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

make -C "$ROOT/driver"
make -C "$ROOT/test"
insmod "$ROOT/driver/button.ko" test_mode=1
LOADED=1

for ((i=0; i<50; i++)); do
    [[ -c /dev/button ]] && break
    sleep 0.1
done
[[ -c /dev/button ]] || { echo "/dev/button not found" >&2; exit 1; }
ls -l /dev/button

timeout 15s "$ROOT/test/button" --check
rmmod button
LOADED=0
echo "[PASS] Module removed"