#!/bin/bash
# elev_dot.c의 함수를 그대로 잘라 와서 PC에서 74HC595 체인 + 788BS 모델로 시험
# 사용: bash run_sim.sh [elev_dot.c 경로]   (기본: ../driver/elev_dot.c)
set -e
D=$(cd "$(dirname "$0")" && pwd)
SRC=${1:-$D/../driver/elev_dot.c}
OUT=$(mktemp -d "${TMPDIR:-/tmp}/elev_dot_sim.XXXXXX")
awk '/^#define ROW_PERIOD_NS/,/^#define COL_BYTE/' "$SRC" > "$OUT/extracted.inc"
for f in dot_shift_byte dot_show_row dot_blank dot_write dot_ioctl; do
  n0=$(wc -l < "$OUT/extracted.inc")
  awk -v f="$f" '$0 ~ "^static [a-z_ ]+[ *]"f"\\(" && $0 !~ /;$/ {p=1} p {print} p && /^}/ {p=0; print ""}' "$SRC" >> "$OUT/extracted.inc"
  [ "$(wc -l < "$OUT/extracted.inc")" -gt "$n0" ] || { echo "함수 $f 를 못 찾음"; exit 2; }
done
clang++ -std=c++17 -Wall -Wno-unused-parameter -Wno-unused-variable \
  -I"$D/../driver" -I"$OUT" -o "$OUT/sim" "$D/sim.cpp"
"$OUT/sim"
