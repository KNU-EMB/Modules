#!/bin/bash
set -euo pipefail
RASPBERRY_PI_IP="${RASPBERRY_PI_IP:-192.168.200.100}"
PROJECT_ROOT="${PROJECT_ROOT:-$HOME/term_project}"

source ~/linux/envsetup

make -C "$PROJECT_ROOT/driver/dot-matrix" KDIR="${KDIR:-$HOME/linux}"

scp "$PROJECT_ROOT/driver/dot-matrix/dot-matrix.ko" "pi@$RASPBERRY_PI_IP:/home/pi/driver/dot-matrix.ko"
