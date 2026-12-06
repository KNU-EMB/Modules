#!/bin/bash
# 도트매트릭스(elev_dot) 드라이버 점검. 실행: sudo bash ~/elev_dot_check.sh
# 준비: ~/elev_dot.ko, ~/dottest (README의 빌드 순서대로 복사해 둔 것)
# 매트릭스가 없어도 1~5번과 8번은 GPIO23(DS)·24(SH_CP)·25(ST_CP) 상태로 판정 가능, 6·7번은 눈으로 확인
LOG=/home/a202402021/elev_dot_check.log
exec > >(tee "$LOG") 2>&1
cd /home/a202402021
echo "== $(date '+%F %T') / $(uname -r)"
lsmod | grep -q '^elev_dot ' && { echo "[이미 로드됨 → rmmod]"; rmmod elev_dot; }

echo; echo "== 0. 로드 전 핀 (23·24·25 모두 ip 기대. 이미 op면 다른 모듈이 쓰는 중)"
pinctrl get 23-25

echo; echo "== 1. insmod elev_dot.ko"
insmod elev_dot.ko && echo "OK"
echo; echo "== 2. dmesg (major 번호 + 'Device created on /dev/elev_dot (nmat=3)' 기대)"
dmesg | tail -n 3
echo; echo "== 3. /dev/elev_dot"
ls -l /dev/elev_dot
grep -w elev_dot /proc/devices

echo; echo "== 4. 핀 기능 (23·24·25 모두 op 기대)"
pinctrl get 23-25

echo; echo "== 5. 행 스캔이 도는지: 그림 없이도 타이머는 1ms마다 행을 바꿈"
echo "   DS(23)에 마지막으로 남는 비트 = 1행일 때만 1 → 40번 읽어 hi가 약 1/8 섞이면 정상, 전부 lo면 타이머 정지"
hi=0; for i in $(seq 40); do pinctrl get 23 | grep -q ' hi' && hi=$((hi+1)); sleep 0.013; done
echo "   GPIO23 hi $hi / 40"

echo; echo "== 6. write 길이 검사 (3바이트 → Invalid argument 기대)"
printf '\x18\x3c\x7e' > /dev/elev_dot && echo "예상과 다름: 3바이트가 받아들여짐"

echo; echo "== 7. 눈으로 확인 (매트릭스 연결 시)"
echo "-- scan: 점 하나가 왼쪽 위 → 오른쪽으로, 줄이 끝나면 다음 줄 (R1C1 → R8C8)"
./dottest scan | tr '\n' ' '; echo "exit=${PIPESTATUS[0]}"
echo "-- all (2초): 64점 전부"; ./dottest all; echo "exit=$?"; sleep 2
echo "-- up (2초): ▲"; ./dottest up; echo "exit=$?"; sleep 2
echo "-- down (2초): ▼"; ./dottest down; echo "exit=$?"; sleep 2
echo "-- scrollup 3: ▲가 위로 흐름"; ./dottest scrollup 3; echo "exit=$?"
echo "-- open / close: 문짝이 양옆으로 열렸다 닫힘"; ./dottest open; sleep 1; ./dottest close; echo "exit=$?"
echo "-- multi: 24바이트 write (nmat=3), 1개만 연결했으면 IN 자리에 ▲"; ./dottest multi; echo "exit=$?"; sleep 2
echo "-- clear"; ./dottest clear; echo "exit=$?"
echo "-- 잘못된 명령 (usage + exit=1 기대)"; ./dottest bogus; echo "exit=$?"

echo; echo "== 8. rmmod elev_dot (타이머 정지 → 화면 끔, 23·24·25 lo 기대)"
rmmod elev_dot && echo "OK"; ls /dev/elev_dot 2>&1
pinctrl get 23-25
dmesg | tail -n 1
chown a202402021:a202402021 "$LOG"
