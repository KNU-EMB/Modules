#!/bin/bash
set -euo pipefail
if [ "$(id -u)" -ne 0 ]; then
    echo "Run with sudo on the Raspberry Pi." >&2
    exit 1
fi
command -v python3 >/dev/null
command -v timeout >/dev/null
MODULE_DIR="${MODULE_DIR:-/home/pi/driver}"
modules=(buzzer button dot-matrix 7-segment)
for module in "${modules[@]}"; do
    module_name="${module//-/_}"
    if grep -q "^$module_name " /proc/modules; then
        echo "Unload $module_name before this check." >&2
        exit 1
    fi
    test -f "$MODULE_DIR/$module.ko"
done
loaded=()
trap 'status=$?; trap - EXIT; for ((i=${#loaded[@]}-1; i>=0; i--)); do rmmod "${loaded[i]}" || status=1; done; exit "$status"' EXIT
for module in "${modules[@]}"; do
    if [ "$module" = button ]; then
        insmod "$MODULE_DIR/$module.ko" test_mode=1
    else
        insmod "$MODULE_DIR/$module.ko"
    fi
    loaded+=("${module//-/_}")
done
if command -v udevadm >/dev/null; then
    udevadm settle
fi
timeout --signal=TERM --kill-after=2s 30s python3 -I - <<'PY'
import errno
import os
import select
import time
import threading

fds = {}
try:
    for name in ('button', 'buzzer', 'dot-matrix', '7-segment'):
        flags = os.O_RDWR | os.O_NONBLOCK if name == 'button' else os.O_WRONLY
        fds[name] = os.open('/dev/' + name, flags)
        try:
            duplicate = os.open('/dev/' + name, flags)
        except OSError as exc:
            assert exc.errno == errno.EBUSY, (name, exc)
        else:
            os.close(duplicate)
            raise AssertionError(name + ' permits duplicate open')
    button = fds['button']
    poller = select.poll()
    poller.register(button, select.POLLIN)
    assert not poller.poll(0)
    try:
        os.read(button, 1)
    except BlockingIOError:
        pass
    else:
        raise AssertionError('empty nonblocking read did not return EAGAIN')
    for event in range(1, 7):
        assert os.write(button, bytes([event])) == 1
        assert poller.poll(1000)
        assert os.read(button, 1) == bytes([event])
        assert not poller.poll(0)
    delayed = threading.Thread(target=lambda: (time.sleep(0.05), os.write(button, b'\x06')))
    delayed.start()
    assert poller.poll(1000)
    assert os.read(button, 1) == b'\x06'
    delayed.join()
    os.set_blocking(button, True)
    delayed = threading.Thread(target=lambda: (time.sleep(0.05), os.write(button, b'\x05')))
    delayed.start()
    assert os.read(button, 1) == b'\x05'
    delayed.join()
    os.set_blocking(button, False)
    for event in range(32):
        os.write(button, bytes([event % 6 + 1]))
    try:
        os.write(button, b'\x01')
    except OSError as exc:
        assert exc.errno == errno.ENOSPC
    else:
        raise AssertionError('FIFO overflow accepted')
    for event in range(32):
        assert os.read(button, 1) == bytes([event % 6 + 1])
    for name, value in [('button', b'\x00'), ('buzzer', b'\x02'),
                        ('7-segment', b'\x03'), ('dot-matrix', b'\x00')]:
        try:
            os.write(fds[name], value)
        except OSError as exc:
            assert exc.errno == errno.EINVAL, (name, exc)
        else:
            raise AssertionError(name + ' accepted invalid input')
    os.write(fds['7-segment'], b'\x01')
    os.write(fds['dot-matrix'], bytes.fromhex('183c7edb18181800 181818db7e3c1800 ff818181818181ff'))
    os.write(fds['buzzer'], b'\x01')
    time.sleep(0.5)
    os.write(fds['buzzer'], b'\x00')
    time.sleep(1.5)
finally:
    for fd in reversed(list(fds.values())):
        os.close(fd)
for name in ('button', 'buzzer', 'dot-matrix', '7-segment'):
    fd = os.open('/dev/' + name, os.O_RDWR | os.O_NONBLOCK)
    os.close(fd)
print('PASS: real module open/read/write/poll/FIFO validation and reopen')
print('VISUAL CHECK: three distinct dot frames, floor 1 and beep; all outputs off after close')
PY
