#!/bin/bash
set -euo pipefail
SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="${PROJECT_ROOT:-$(cd -- "$SCRIPT_DIR/../.." && pwd)}"
RASPBERRY_PI_IP="${RASPBERRY_PI_IP:-192.168.200.100}"
ENVSETUP="${ENVSETUP:-$HOME/linux/envsetup}"
if [ -f "$ENVSETUP" ]; then
    source "$ENVSETUP"
fi
KDIR="${KDIR:-/lib/modules/$(uname -r)/build}"
make -C "$PROJECT_ROOT/7-segment/driver" KDIR="$KDIR"
if [ "${SKIP_SCP:-0}" = 1 ]; then
    exit 0
fi
ssh "pi@$RASPBERRY_PI_IP" 'mkdir -p /home/pi/driver'
scp "$PROJECT_ROOT/7-segment/driver/7-segment.ko" "pi@$RASPBERRY_PI_IP:/home/pi/driver/7-segment.ko"
