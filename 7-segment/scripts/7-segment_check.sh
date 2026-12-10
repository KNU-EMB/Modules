#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/7-segment.ko
trap 'sudo rmmod 7_segment' EXIT

lsmod | grep -w '7_segment'

ls -l /dev/7-segment

sudo dmesg | tail -n 10

printf '\x01' | sudo tee /dev/7-segment >/dev/null
sleep 2
printf '\x02' | sudo tee /dev/7-segment >/dev/null
sleep 2
printf '\x01' | sudo tee /dev/7-segment >/dev/null
sleep 2
