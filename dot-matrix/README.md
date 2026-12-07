# Dot-Matrix

2층 엘리베이터 프로젝트의 8x8 도트매트릭스 드라이버입니다. 엘리베이터 안(IN)과 1층(OUT1), 2층(OUT2) 홀에 하나씩 달린 788BS 도트매트릭스에 운행 방향(▲ ▼)과 문 열림, 닫힘을 그립니다. 담당은 임창학입니다.

## 폴더 구성

| 경로 | 내용 |
|---|---|
| `driver/` | 커널 모듈 `elev_dot.c`, 앱과 함께 쓰는 정의 `elev_dot.h`, `Makefile` |
| `test/` | 2차 면담 단독 시연 프로그램 `dottest.c`, `Makefile` |
| `scripts/elev_dot_check.sh` | Pi에서 모듈 적재부터 제거까지 한 번에 점검하고 로그를 남기는 스크립트 |
| `sim/` | PC에서 드라이버 함수를 74HC595 체인과 788BS 모델에 돌려 보는 시뮬레이터 |

## 하드웨어 연결

GPIO는 레지스터를 직접 제어하며 gpiod, WiringPi, 커널 기존 드라이버는 쓰지 않습니다.

| 신호 | GPIO | 헤더 핀 |
|---|---|---|
| DS (데이터) | 23 | 16 |
| SH_CP (시프트 클럭) | 24 | 18 |
| ST_CP (래치 클럭) | 25 | 22 |

74HC595 여섯 개를 한 줄로 이어 씁니다. 순서는 GPIO23에서 U4(IN 행), U5(IN 열), U6(OUT1 행), U7(OUT1 열), U8(OUT2 행), U9(OUT2 열)입니다. 행 칩의 Q0부터 Q7은 788BS의 R1부터 R8에 바로 연결하고, 열 칩의 Q0부터 Q7은 1kΩ 저항을 거쳐 C1부터 C8에 연결합니다. 788BS는 행이 애노드, 열이 캐소드라서 행 칩이 HIGH이고 열 칩이 LOW인 점만 켜집니다.

788BS 핀 번호는 행이 R1=9, R2=14, R3=8, R4=12, R5=1, R6=7, R7=2, R8=5이고 열이 C1=13, C2=3, C3=4, C4=10, C5=6, C6=11, C7=15, C8=16입니다. 자료 기준 값이라 키트 부품과 다르면 배선을 바꿔야 합니다.

## 동작 방식

한 번에 한 행만 켜고 hrtimer가 1ms마다 다음 행으로 넘어갑니다. 8ms에 한 화면을 그리므로 눈에는 모든 점이 동시에 켜진 것처럼 보입니다. 매 tick마다 세 매트릭스의 열 바이트와 행 바이트 6개를 밀어 넣고 ST_CP를 한 번 올려서 세 매트릭스의 같은 행을 동시에 바꿉니다.

write는 화면 버퍼만 바꾸고 실제로 그리는 일은 타이머가 계속 합니다. 그래서 앱이 버튼을 기다리는 동안에도 화면이 유지되고, 시연 프로그램이 끝나도 그림이 남습니다.

| 인터페이스 | 의미 |
|---|---|
| `write` 8바이트 | 모든 매트릭스에 같은 그림 |
| `write` 24바이트 | [IN, OUT1, OUT2] 순서로 각각 다른 그림 |
| `ioctl(ELEV_DOT_CLEAR)` | 전부 끄기 |
| `ioctl(ELEV_DOT_FILL)` | 전부 켜기 (점 불량 확인) |

한 바이트가 한 행(위에서 아래)이고 bit7이 왼쪽 점입니다. 매트릭스를 하나만 꽂아도 마지막에 보낸 16비트가 U4와 U5에 남기 때문에 그대로 동작합니다. 8바이트나 24바이트가 아닌 write는 `-EINVAL`을 돌려주고, 모르는 ioctl은 수업 코드처럼 아무것도 바꾸지 않고 0을 돌려줍니다.

## 수업 7segment.c와의 관계

10주차 수업의 `7segment.c`를 확장해서 만들었습니다. 장치 등록과 열기, 닫기, ioremap과 GPFSEL 설정, 595로 한 비트씩 미는 반복문, init과 exit 순서, 주석은 수업 코드 그대로입니다. 매트릭스 때문에 바뀐 곳은 네 군데입니다.

| 바뀐 곳 | 이유 |
|---|---|
| hrtimer가 1ms마다 한 행씩 그림 | 매트릭스는 한 번에 한 행만 켤 수 있어서 계속 다시 그려야 함 |
| 화면 버퍼 `fb`와 spinlock | write와 타이머가 같은 그림을 쓰고 읽음 |
| ST_CP 세 줄을 반복문 밖으로 (48비트를 다 민 뒤 한 번) | 비트마다 래치하면 밀리는 도중의 상태가 보여서 고스트가 생김 |
| write 길이 검사 (8 또는 24바이트) | 받은 길이만큼 24바이트 버퍼에 복사하므로 |

통합 앱에서는 `elev_dot.h`를 include해서 같은 ioctl 번호를 씁니다.

```c
#include "elev_dot.h"

int fd = open(ELEV_DOT_DEV, O_WRONLY);
uint8_t up[8] = {0x18, 0x3C, 0x7E, 0xDB, 0x18, 0x18, 0x18, 0x00};
write(fd, up, sizeof(up));
ioctl(fd, ELEV_DOT_CLEAR, NULL);
```

## 빌드 (Raspberry Pi 4B, 커널 6.18)

직접 빌드한 커널로 부팅한 상태에서 Pi에서 빌드합니다.

```sh
scp -r dot-matrix a202402021:~/
ssh a202402021
cd ~/dot-matrix/driver && make && cp elev_dot.ko ~
cd ~/dot-matrix/test && make && cp dottest ~
cp ~/dot-matrix/scripts/elev_dot_check.sh ~
sudo bash ~/elev_dot_check.sh
```

커널 6.13부터는 `hrtimer_init` 대신 `hrtimer_setup`을 쓰므로 `LINUX_VERSION_CODE`로 두 경로를 모두 넣었습니다.

## 시연 (2차 면담)

```sh
sudo insmod elev_dot.ko
dmesg | tail -3
ls -l /dev/elev_dot
sudo ./dottest up
sudo ./dottest scrollup 5
sudo ./dottest open
sudo ./dottest close
sudo ./dottest demo
sudo ./dottest clear
sudo rmmod elev_dot
```

`dottest` 명령은 `up`, `down`, `scrollup`, `scrolldown`, `open`, `close`, `scan`, `all`, `clear`, `multi`, `demo`입니다. 인자 없이 실행하면 설명이 나옵니다. `scan`은 점 하나를 R1C1부터 R8C8까지 차례로 켜므로 배선 확인에 씁니다. 점이 오른쪽에서 출발하면 좌우가 뒤집힌 것이니 `COL_BYTE`에서 `bitrev8`를 빼고, 위아래가 뒤집히면 `ROW_BYTE`를 `(1 << (7 - (r)))`로 바꿉니다.

## PC 시뮬레이터

```sh
bash sim/run_sim.sh
```

`elev_dot.c`에서 시프트, 행 그리기, 끄기, write, ioctl 함수를 그대로 잘라 와서 GPSET0와 GPCLR0 쓰기를 핀 레벨로 바꾸고, 74HC595 여섯 개와 788BS를 흉내 낸 모델에 돌립니다. 매트릭스 3개에 무작위 그림 150장을 넣었을 때 tick마다 정확히 한 행만 켜지는지, 8 tick을 합치면 원래 그림과 같은지, 종료 뒤 모두 꺼지는지, write 길이와 ioctl 처리가 맞는지 검사합니다. `udelay`를 가상 시간으로 세어 밀리는 도중에 켜지면 안 되는 점이 켜지는지(고스트)도 봅니다. 일부러 틀린 코드(좌우 반전, 행과 열 순서 바꿈, 체인 순서 뒤집기, 행 극성 반전, 수업처럼 비트마다 래치)는 모두 실패로 잡힙니다. 비트마다 래치하면 ▲에서 켜지면 안 되는 점 40개가 진짜 점 밝기의 최대 약 21%로 켜집니다.

## 현재 상태

PC 시뮬레이터는 통과했고, Debian arm64 커널 헤더 6.12와 7.3에서 `W=1` 경고 없이 컴파일됩니다. Pi 6.18에서의 빌드, insmod, 실제 점등과 밝기는 아직 확인하지 않았습니다. 1/8 듀티에 1kΩ이라 어둡게 보일 수 있으며, 저항을 줄이기 전에 한 행 8점의 전류 합이 74HC595 허용치 안인지 먼저 계산해야 합니다.
