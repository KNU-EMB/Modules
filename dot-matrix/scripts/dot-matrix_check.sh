#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/elev_dot.ko
trap 'sudo rmmod elev_dot' EXIT

lsmod | grep -w 'elev_dot'

ls -l /dev/elev_dot

sudo dmesg | tail -n 10

printf '\x18\x3c\x7e\xdb\x18\x18\x18\x00' | sudo tee /dev/elev_dot >/dev/null
sleep 2
printf '\x18\x18\x18\xdb\x7e\x3c\x18\x00' | sudo tee /dev/elev_dot >/dev/null
sleep 2
printf '\x00\x00\x00\x00\x00\x00\x00\x00' | sudo tee /dev/elev_dot >/dev/null
