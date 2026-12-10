#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/7-segment.ko
trap 'sudo rmmod 7_segment' EXIT

lsmod | grep -w '7_segment'

ls -l /dev/7-segment

sudo dmesg | tail -n 10

sudo bash -c '
exec 3>/dev/7-segment
printf "\x01" >&3
sleep 2
printf "\x02" >&3
sleep 2
printf "\x01" >&3
sleep 2
exec 3>&-
'
