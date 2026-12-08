# Full Test

2층 엘리베이터 프로젝트의 전체 회로 테스트입니다. 팀 드라이버 4개(button, buzzer, 7-segment, dot-matrix)를 한꺼번에 적재하고, 각 부품과 칩 체인 순서, 네 드라이버를 함께 쓰는 짧은 운행 시나리오까지 확인합니다. 드라이버 코드는 각 모듈 폴더의 것을 그대로 쓰며 이 폴더에서는 고치지 않습니다.

## 폴더 구성

| 경로 | 내용 |
|---|---|
| `test/full_test.c` | 네 장치를 열어 차례로 확인하는 테스트 프로그램, `Makefile` |
| `scripts/full_build.sh` | 호스트 PC에서 모듈 4개와 테스트를 크로스 컴파일하고 Pi로 복사 |
| `scripts/full_check.sh` | Pi에서 모듈 적재, 핀 확인, `full_test` 실행, 제거까지 한 번에 하고 로그를 남김 |
| `.gitignore` | `build/`, 테스트 실행 파일, 로그 제외 |

## 빌드 (호스트 PC)

`button/scripts/button_build.sh`와 같은 방식입니다. `~/linux`의 커널 소스와 `envsetup`으로 크로스 컴파일한 뒤 `pi@192.168.200.100`으로 복사합니다. 저장소 어디서 실행해도 됩니다.

```sh
bash full-test/scripts/full_build.sh

# Pi 주소, 계정, 커널 소스 위치가 다르면
PI_IP=192.168.200.101 PI_USER=pi KDIR=~/linux bash full-test/scripts/full_build.sh

# 복사 없이 빌드만
SKIP_SCP=1 bash full-test/scripts/full_build.sh
```

스크립트가 하는 일은 다음과 같습니다.

1. 네 모듈의 `Makefile`과 소스만 `full-test/build/`로 복사합니다. 각 모듈 폴더에는 빌드 결과물이 남지 않습니다.
2. 모듈마다 Makefile의 `KDIR` 값이 달라서(`~/linux`, `/lib/modules/...`) 명령줄에서 같은 `KDIR`로 덮어써 빌드합니다.
3. `full_test`를 `-static`으로 빌드합니다.
4. `button.ko`, `buzzer.ko`, `sseg.ko`, `elev_dot.ko`, `full_test`, `full_check.sh`를 `build/pi/`에 모아 Pi의 `~/full_test/`로 보냅니다. 연결은 한 번이라 비밀번호도 한 번 묻습니다.

7-segment는 Makefile이 `sseg.o`를 만드는데 소스 파일 이름이 `7-segment.c`라서 원래 폴더에서는 빌드되지 않습니다. 스크립트는 복사본의 이름을 `sseg.c`로 맞춰 빌드하고 그 사실을 출력합니다.

## 실행 (Pi)

```sh
cd ~/full_test
bash full_check.sh              # 버튼은 실제 입력 (적재가 실패하면 가상 입력으로 바꿔 계속)
bash full_check.sh --virtual    # 버튼 회로 없이 가상 입력 (test_mode=1)
bash full_check.sh --auto       # 질문 없이 진행
bash full_check.sh dot          # 한 부분만: 7seg, dot, buzzer, button, scenario
```

`full_check.sh`는 다음 순서로 진행하고 화면 내용을 `full_check.log`에도 남깁니다. 중간에 실패하면 자신이 적재한 모듈을 제거하고 끝납니다.

| 단계 | 내용 |
|---|---|
| 0 | `.ko` 4개와 `full_test`가 있는지, 각 모듈의 vermagic이 `uname -r`과 같은지 |
| 1 | 리본 케이블 방향: 쓰지 않는 GPIO 9, 19, 21이 `lo`인지 (`hi`면 5V가 GPIO에 들어갈 수 있어 중단) |
| 2 | 이미 적재된 같은 모듈 제거 |
| 3 | 적재 전 핀 상태 |
| 4 | `buzzer`, `sseg`, `elev_dot`, `button` 순서로 insmod |
| 5 | `lsmod`, `/dev` 장치 4개, `test_mode`, `dmesg` |
| 6 | 출력 핀 7개(17, 18, 22, 23, 24, 25, 27)가 `op`인지, 실제 입력 모드면 버튼 핀 6개가 `ip`, `hi`인지 |
| 7 | `full_test` 실행 |
| 8 | 반대 순서로 rmmod |

`full_test`만 따로 실행할 수도 있습니다.

```sh
sudo ./full_test [all|7seg|dot|buzzer|button|scenario] [--auto]
```

## 테스트 항목

드라이버가 거절해야 하는 입력은 자동으로 판정합니다. 눈이나 귀로 봐야 하는 항목은 보여야 할 모습을 출력하고, 맞으면 Enter, 다르면 `n`을 입력합니다. `n`이면 확인할 배선을 결과에 함께 적습니다.

| 부분 | 자동 판정 | 눈과 귀로 확인 |
|---|---|---|
| 7세그먼트 | 값 0, 값 3, 2바이트 write는 `EINVAL` | 세 개 모두 8, 모두 꺼짐, IN만 2, OUT1만 2, OUT2만 2, 세 개 모두 1 |
| 도트매트릭스 | 두 번째 open은 `EBUSY`, 3바이트 write는 `EINVAL` | 전부 켜기, 전부 끄기, 가로줄과 세로줄 훑기, 글자 F 방향, IN만 ▲, OUT1만 ▲, OUT2만 ▲, 세 개 모두 ▼ |
| 부저 | 값 2, 2바이트 write는 `EINVAL` | 0.5초 한 번, 짧게 세 번 |
| 버튼 (가상 입력) | 빈 FIFO는 `EAGAIN`, 값 0은 `EINVAL`, 1~6을 write한 그대로 read | 없음 (실제 버튼은 SKIP) |
| 버튼 (실제 입력) | 빈 FIFO는 `EAGAIN`, write는 `EPERM`, 버튼 6개를 하나씩 눌러 번호 확인 (10초 제한, 떨림 횟수 표시) | 없음 |
| 시나리오 | 2층 호출(OUT2 ▼ 또는 안쪽 2층) 받기 | ▲가 위로 흐름, 숫자 세 곳 2와 삐 0.5초, 문 열림과 닫힘 |

칩 순서는 일부러 한 곳만 다르게 보내서 확인합니다. 7세그는 write 한 번이 칩 하나 분량이라 먼저 쓴 값이 OUT2까지 밀려가고, 도트는 24바이트를 IN, OUT1, OUT2 순서로 보냅니다. 글자 F는 좌우나 위아래가 뒤집히면 바로 보이므로 R, C 핀 순서 확인에 씁니다.

## 결과 읽기

마지막에 항목별 결과와 개수를 출력합니다.

| 표시 | 의미 |
|---|---|
| PASS | 통과 |
| FAIL | 실패, 뒤에 확인할 배선이나 원인 |
| SKIP | 이번 실행에서 확인하지 않음 (가상 입력의 실제 버튼, 자동 모드의 버튼 누르기) |
| LOOK | 자동 모드라 눈이나 귀로 확인하지 않은 항목 |

종료 코드는 FAIL이 없으면 0, 있으면 1, 사용법 오류는 2입니다. Ctrl+C로 멈추면 부저와 도트매트릭스를 끄고 끝냅니다.

## 알아 둘 점

- 7세그 드라이버는 write 한 번에 8비트만 밀어서, 한 번만 쓰면 IN만 바뀌고 이전 값은 OUT1, OUT2로 밀립니다. 세 곳에 같은 층을 띄우려면 같은 값을 세 번 써야 하며, 이 테스트도 세 번 씁니다.
- 버튼의 실제 입력 모드는 GPIO 컨트롤러의 상위 IRQ를 직접 `request_irq()`하므로 커널에 따라 적재가 실패할 수 있습니다(button README의 현재 상태 참고). 이때 `full_check.sh`는 `dmesg`를 보여 주고 가상 입력 모드로 바꿔 나머지를 계속합니다.
- 부저 드라이버는 장치를 닫을 때 부저를 끕니다. 그래서 테스트는 부저 장치를 끝까지 열어 둡니다.
- 버튼 드라이버에는 `poll`이 없어서 테스트는 `O_NONBLOCK`으로 10ms마다 읽어 기다립니다.

## 현재 상태

Docker의 Debian arm64 환경에서 커널 헤더 6.12와 7.3으로 네 모듈과 `full_test`를 `full_build.sh`로 빌드했고(컴파일 경고 없음, modpost의 `MODULE_DESCRIPTION` 없음 안내만 있음), 드라이버 규칙을 흉내 낸 가짜 장치로 `full_test`의 자동 판정, 대화형 답변, 버튼 순서 오류와 시간 초과, 떨림 처리를 확인했습니다. 일부러 틀리게 만든 장치 5종(7세그 값 3 허용, 도트 중복 open 허용, 도트 3바이트 허용, 부저 값 2 허용, 버튼 번호 바뀜)은 모두 FAIL로 잡혔습니다. `full_check.sh`는 가짜 insmod와 pinctrl로 정상 적재, 버튼 적재 실패 시 가상 입력 전환, 리본 케이블 경고 중단, 중간 실패 시 정리를 확인했습니다. 실제 Pi와 회로에서는 아직 실행하지 않았습니다.
