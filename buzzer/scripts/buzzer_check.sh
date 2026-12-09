#!/bin/bash
set -euo pipefail

sudo insmod /home/pi/driver/buzzer.ko
trap 'sudo rmmod buzzer' EXIT

lsmod | grep -w 'buzzer'

ls -l /dev/buzzer

sudo dmesg | tail -n 10

sudo bash -c '
exec 3>/dev/buzzer
printf "\x01" >&3
sleep 0.5
printf "\x00" >&3
exec 3>&-
'
