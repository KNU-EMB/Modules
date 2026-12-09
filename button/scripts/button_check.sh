#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/button.ko
trap 'sudo rmmod button' EXIT

lsmod | grep -w 'button'

ls -l /dev/button

sudo dmesg | tail -n 10

for i in {1..6}; do
    sudo dd if=/dev/button bs=1 count=1 status=none | od -An -tu1
done
