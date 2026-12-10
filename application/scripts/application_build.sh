#!/bin/bash
set -euo pipefail
RASPBERRY_PI_IP="${RASPBERRY_PI_IP:-192.168.200.100}"
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="${PROJECT_ROOT:-$(cd -- "$SCRIPT_DIR/../.." && pwd)}"

ENVSETUP="${ENVSETUP:-$HOME/linux/envsetup}"
if [ -f "$ENVSETUP" ]; then
    source "$ENVSETUP"
fi

if [ -n "${CROSS_COMPILE:-}" ]; then
    compiler="${CROSS_COMPILE}gcc"
else
    compiler="${CC:-gcc}"
fi

make -C "$PROJECT_ROOT/application" clean
make -C "$PROJECT_ROOT/application" CC="$compiler"

if [ "${SKIP_SCP:-0}" = 1 ]; then
    exit 0
fi

machine=$(LC_ALL=C readelf -h "$PROJECT_ROOT/application/elevator" | awk -F: '/Machine:/ {gsub(/^[ \t]+|[ \t]+$/, "", $2); print $2}')
case "$machine" in
    AArch64|ARM) ;;
    *) echo "Refusing to deploy non-ARM executable: $machine. Check CC/CROSS_COMPILE." >&2; exit 1 ;;
esac

remote_info=$(ssh "pi@$RASPBERRY_PI_IP" 'uname -m; getconf LONG_BIT')
mapfile -t target <<< "$remote_info"
case "$machine:${target[0]:-}:${target[1]:-}" in
    AArch64:aarch64:64|ARM:armv6l:32|ARM:armv7l:32|ARM:armv8l:32) ;;
    *) echo "ELF architecture and Pi kernel/userspace bitness do not match: $machine / $remote_info" >&2; exit 1 ;;
esac

ssh "pi@$RASPBERRY_PI_IP" 'mkdir -p /home/pi/application'
scp "$PROJECT_ROOT/application/elevator" "pi@$RASPBERRY_PI_IP:/home/pi/application/elevator"
