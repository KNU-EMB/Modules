#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/button.ko test_mode=1

lsmod | grep button

ls -l /dev/button

sudo dmesg | tail -n 10

cat /sys/module/button/parameters/test_mode

sudo ./button