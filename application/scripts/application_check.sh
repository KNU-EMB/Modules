#!/bin/bash
set -euo pipefail
loaded=()
trap 'status=$?; trap - EXIT; for ((i=${#loaded[@]}-1; i>=0; i--)); do sudo rmmod "${loaded[i]}" || status=1; done; exit "$status"' EXIT

for module in buzzer button elev_dot sseg; do
    if ! grep -q "^$module " /proc/modules; then
        sudo insmod "/home/pi/driver/$module.ko"
        loaded+=("$module")
    fi
done

if [ -r /sys/module/button/parameters/test_mode ] && grep -Eq '^[Yy1]' /sys/module/button/parameters/test_mode; then
    echo "Button is in test_mode. Reload button in normal mode before running the application." >&2
    exit 1
fi

ls -l /dev/buzzer /dev/button /dev/elev_dot /dev/7segment

sudo dmesg | tail -n 10

sudo /home/pi/application/elevator "$@"
