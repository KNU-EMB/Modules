#!/bin/bash
set -euo pipefail
RASBERRY_PI_IP="192.168.200.100"

source ~/linux/envsetup

make -C ~/term_project/driver/button
make -C ~/term_project/test/button

scp ~/term_project/driver/button/button.ko pi@$RASBERRY_PI_IP:/home/pi/driver/button.ko
scp ~/term_project/test/button/button pi@$RASBERRY_PI_IP:/home/pi/test/button