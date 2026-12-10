#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/dot-matrix.ko
trap 'sudo rmmod dot_matrix' EXIT

lsmod | grep -w 'dot_matrix'

ls -l /dev/dot-matrix

sudo dmesg | tail -n 10

sudo bash -c '
exec 3>/dev/dot-matrix
printf "\x18\x3c\x7e\xdb\x18\x18\x18\x00" >&3
sleep 2
printf "\x18\x18\x18\xdb\x7e\x3c\x18\x00" >&3
sleep 2
printf "\x18\x3c\x7e\xdb\x18\x18\x18\x00\x18\x18\x18\xdb\x7e\x3c\x18\x00\xff\x81\x81\x81\x81\x81\x81\xff" >&3
sleep 2
exec 3>&-
'
