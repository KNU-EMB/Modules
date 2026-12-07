#!/bin/bash
set -e

cd "$(dirname "$0")/../driver"

make
sudo insmod buzzer.ko