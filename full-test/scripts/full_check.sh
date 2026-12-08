#!/bin/bash
# 전체 회로 점검 (Pi에서 실행): 모듈 4개 적재 -> full_test -> 제거, 화면 내용은 full_check.log에도 남음
# 준비: full_build.sh가 이 폴더에 button.ko, buzzer.ko, sseg.ko, elev_dot.ko, full_test를 복사해 둠
# 실행: bash full_check.sh               버튼은 실제 입력 (적재 실패하면 가상 입력으로 바꿔 계속)
#       bash full_check.sh --virtual     버튼 회로 없이 가상 입력 (test_mode=1)
#       bash full_check.sh --auto        질문 없이 진행 (눈과 귀로 볼 항목은 LOOK)
#       bash full_check.sh dot           한 부분만: 7seg, dot, buzzer, button, scenario
set -u
cd "$(dirname "$0")"
LOG="$PWD/full_check.log"
exec > >(tee "$LOG") 2>&1

SUDO=""
[ "$(id -u)" -eq 0 ] || SUDO="sudo"

VIRTUAL=0
ARGS=()
for a in "$@"; do
    if [ "$a" = "--virtual" ]; then
        VIRTUAL=1
    else
        ARGS+=("$a")
    fi
done

MODS=(buzzer sseg elev_dot button)          # 적재 순서, 제거는 반대
OUT_PINS="17 18 22 23 24 25 27"             # 7세그 17, 18, 27 / 부저 22 / 도트 23, 24, 25
BTN_PINS="5 6 12 13 16 26"
LOADED=()

pins() {        # pins "5 6 12": 핀 상태 출력
    local list
    list=$(echo "$1" | tr ' ' ',')
    if command -v pinctrl >/dev/null; then
        pinctrl get "$list"
    elif command -v raspi-gpio >/dev/null; then
        raspi-gpio get "$list"
    else
        echo "(pinctrl, raspi-gpio 없음: 핀 확인 건너뜀)"
    fi
}

load() {        # load <모듈> [인자...]
    if $SUDO insmod "./$1.ko" "${@:2}"; then
        LOADED+=("$1")
        echo "insmod $* OK"
        return 0
    fi
    return 1
}

unload_all() {
    local i
    for ((i = ${#LOADED[@]} - 1; i >= 0; i--)); do
        $SUDO rmmod "${LOADED[i]}" && echo "rmmod ${LOADED[i]} OK"
    done
    LOADED=()
}
trap unload_all EXIT

echo "== $(date '+%F %T') / $(uname -r) / $(tr -d '\0' < /proc/device-tree/model 2>/dev/null)"

echo; echo "== 0. 파일과 커널 버전 (vermagic의 첫 값이 uname -r과 같아야 insmod 됨)"
MODINFO=$(command -v modinfo || echo /sbin/modinfo)
for m in "${MODS[@]}"; do
    if [ ! -f "$m.ko" ]; then
        echo "없음: $m.ko (호스트에서 full_build.sh로 빌드하고 복사)"
        exit 1
    fi
    vm=$($MODINFO -F vermagic "./$m.ko" | cut -d' ' -f1)
    if [ "$vm" = "$(uname -r)" ]; then
        echo "$m.ko  $vm  OK"
    else
        echo "$m.ko  $vm  != $(uname -r)  (다른 커널로 빌드됨, insmod 실패 가능)"
    fi
done
[ -x full_test ] || { echo "없음: full_test"; exit 1; }

echo; echo "== 1. 리본 케이블 방향 (안 쓰는 9, 19, 21번은 lo여야 함)"
pins "9 19 21"
if pins "9 19 21" | grep -Eq '\| hi|level=1'; then
    echo "!! hi가 있음: 리본 케이블이 거꾸로면 GPIO에 5V가 들어감. 전원을 뽑고 케이블 방향 확인"
    if [ "${FORCE:-0}" != "1" ]; then
        echo "   (괜찮은 것을 확인했으면 FORCE=1 bash full_check.sh)"
        exit 1
    fi
fi

echo; echo "== 2. 이미 적재된 모듈 제거"
for ((i = ${#MODS[@]} - 1; i >= 0; i--)); do
    if lsmod | grep -q "^${MODS[i]} "; then
        $SUDO rmmod "${MODS[i]}" && echo "rmmod ${MODS[i]} OK"
    fi
done

echo; echo "== 3. 적재 전 핀 (모두 ip 기대, 이미 op면 다른 모듈이 쓰는 중)"
pins "$BTN_PINS $OUT_PINS"

echo; echo "== 4. insmod"
load buzzer || exit 1
load sseg || exit 1
load elev_dot || exit 1
if [ "$VIRTUAL" = "1" ]; then
    load button test_mode=1 || exit 1
elif ! load button test_mode=0; then
    echo "!! 버튼 실제 입력 모드 적재 실패:"
    $SUDO dmesg | tail -n 5
    echo "   가상 입력 모드(test_mode=1)로 바꿔 계속 (실제 버튼은 이번에 확인 못 함)"
    load button test_mode=1 || exit 1
fi

echo; echo "== 5. 장치와 커널 메시지"
lsmod | grep -E '^(button|buzzer|sseg|elev_dot) '
ls -l /dev/button /dev/buzzer /dev/7segment /dev/elev_dot
echo "button test_mode = $(cat /sys/module/button/parameters/test_mode 2>/dev/null)"
$SUDO dmesg | tail -n 15

echo; echo "== 6. 적재 후 핀 (출력 7개는 op, 실제 입력 모드면 버튼 6개는 ip pu hi)"
pins "$OUT_PINS $BTN_PINS"
if command -v pinctrl >/dev/null; then
    bad=0
    for p in $OUT_PINS; do
        pinctrl get "$p" | grep -Eq ": op " || { echo "!! GPIO$p가 출력이 아님"; bad=1; }
    done
    if [ "$(cat /sys/module/button/parameters/test_mode 2>/dev/null)" = "N" ]; then
        for p in $BTN_PINS; do
            pinctrl get "$p" | grep -Eq ": ip .*\| hi" || { echo "!! GPIO$p가 입력 hi가 아님 (눌린 채이거나 GND에 닿음)"; bad=1; }
        done
    fi
    [ "$bad" = "0" ] && echo "핀 판정 OK"
fi

echo; echo "== 7. full_test ${ARGS[*]+${ARGS[*]}}"
$SUDO ./full_test ${ARGS[@]+"${ARGS[@]}"}
rc=$?

echo; echo "== 8. rmmod"
unload_all
ls /dev/button /dev/buzzer /dev/7segment /dev/elev_dot 2>&1
pins "$OUT_PINS"

echo; echo "== full_test exit=$rc (0 = FAIL 없음, 1 = FAIL 있음), 로그 $LOG"
exit "$rc"
