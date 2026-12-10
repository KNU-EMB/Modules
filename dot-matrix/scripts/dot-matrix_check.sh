#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/dot-matrix.ko
trap 'sudo rmmod dot_matrix' EXIT

lsmod | grep -w 'dot_matrix'

ls -l /dev/dot-matrix

sudo dmesg | tail -n 10

printf '\x18\x3c\x7e\xdb\x18\x18\x18\x00' | sudo tee /dev/dot-matrix >/dev/null
sleep 2
printf '\x18\x18\x18\xdb\x7e\x3c\x18\x00' | sudo tee /dev/dot-matrix >/dev/null
sleep 2
printf '\x00\x00\x00\x00\x00\x00\x00\x00' | sudo tee /dev/dot-matrix >/dev/null
