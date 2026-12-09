#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/sseg.ko
trap 'sudo rmmod sseg' EXIT

lsmod | grep -w 'sseg'

ls -l /dev/7segment

sudo dmesg | tail -n 10

printf '\x01' | sudo tee /dev/7segment >/dev/null
sleep 2
printf '\x02' | sudo tee /dev/7segment >/dev/null
sleep 2
printf '\x01' | sudo tee /dev/7segment >/dev/null
sleep 2
