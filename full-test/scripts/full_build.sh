#!/bin/bash
# 전체 테스트 빌드: 호스트 PC에서 크로스 컴파일한 뒤 Pi로 복사 (button/scripts/button_build.sh와 같은 방식)
# 실행: bash full-test/scripts/full_build.sh   (저장소 어디서 실행해도 됨)
# 바꿀 수 있는 값: PI_IP, PI_USER, PI_DIR, KDIR, SKIP_SCP=1 (복사 안 함)
#   예: PI_IP=192.168.200.101 bash full-test/scripts/full_build.sh
set -eo pipefail

RASPBERRY_PI_IP="${PI_IP:-192.168.200.100}"
PI_USER="${PI_USER:-pi}"
PI_DIR="${PI_DIR:-/home/$PI_USER/full_test}"
KDIR="${KDIR:-$HOME/linux}"

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
STAGE="$ROOT/full-test/build"
OUT="$STAGE/pi"

if [ -f "$KDIR/envsetup" ]; then
    source "$KDIR/envsetup"
else
    echo "경고: $KDIR/envsetup 없음. ARCH와 CROSS_COMPILE이 설정돼 있는지 확인" >&2
fi
set -u
echo "KDIR=$KDIR ARCH=${ARCH:-} CROSS_COMPILE=${CROSS_COMPILE:-}"

# 모듈마다 Makefile과 소스만 build/로 복사해서 빌드 (각자 폴더에 빌드 결과물을 남기지 않음)
stage() {
    local src="$ROOT/$1" dst="$STAGE/$2" f
    mkdir -p "$dst"
    for f in "$src"/Makefile "$src"/*.c "$src"/*.h; do
        if [ -e "$f" ]; then
            cp "$f" "$dst/"
        fi
    done
}

# Makefile의 obj-m 이름과 .c 파일 이름이 다르면 복사본 이름을 Makefile에 맞춤
match_name() {
    local dst="$STAGE/$1" mod c
    mod=$(sed -n 's/^obj-m[[:space:]]*+*=[[:space:]]*\([A-Za-z0-9_-]*\)\.o.*/\1/p' "$dst/Makefile" | head -n 1)
    if [ -n "$mod" ] && [ ! -e "$dst/$mod.c" ]; then
        c=$(ls "$dst"/*.c | head -n 1)
        echo "참고: $1/driver/Makefile은 $mod.o를 만드는데 소스는 $(basename "$c")라서 복사본을 $mod.c로 바꿔 빌드"
        mv "$c" "$dst/$mod.c"
    fi
}

rm -rf "$STAGE"
mkdir -p "$OUT"

stage button/driver button
stage buzzer/driver buzzer
stage 7-segment/driver 7-segment
stage dot-matrix/driver dot-matrix
match_name 7-segment

# 모듈 Makefile마다 KDIR이 달라서 (~/linux, /lib/modules/...) 명령줄에서 같은 KDIR로 덮어씀
for m in button buzzer 7-segment dot-matrix; do
    echo "== $m"
    make -C "$STAGE/$m" KDIR="$KDIR"
done

echo "== full-test"
make -C "$ROOT/full-test/test"

cp "$STAGE/button/button.ko" "$STAGE/buzzer/buzzer.ko" "$STAGE/7-segment/sseg.ko" \
   "$STAGE/dot-matrix/elev_dot.ko" "$ROOT/full-test/test/full_test" \
   "$ROOT/full-test/scripts/full_check.sh" "$OUT/"
echo "== Pi로 보낼 파일 ($OUT)"
ls -l "$OUT"

if [ "${SKIP_SCP:-0}" = "1" ]; then
    echo "SKIP_SCP=1: 복사 안 함"
    exit 0
fi

# 폴더 만들기와 복사를 연결 한 번으로 (비밀번호도 한 번)
tar -C "$OUT" -cf - . | ssh "$PI_USER@$RASPBERRY_PI_IP" "mkdir -p $PI_DIR && tar -C $PI_DIR -xf -"
echo "복사 완료: $PI_USER@$RASPBERRY_PI_IP:$PI_DIR"
echo "Pi에서 실행: cd $PI_DIR && bash full_check.sh"
