# Button

Raspberry Pi 4B(BCM2711)용 2층 엘리베이터 Button 드라이버입니다. GPIO 레지스터를 직접 제어합니다.

| 입력 | BCM GPIO | 이벤트 |
|---|---:|---:|
| IN 1층 | 5 | 1 |
| IN 2층 | 6 | 2 |
| IN 열림 | 12 | 3 |
| IN 닫힘 | 16 | 4 |
| OUT1 상행 | 13 | 5 |
| OUT2 하행 | 26 | 6 |

GPIO와 GND 사이에 연결한 버튼 6개를 읽습니다. 내부 pull-up을 사용하며, 회로의 외부 pull-up과 함께 사용할 수 있습니다.

## 동작 방식

- 약 5ms 간격으로 GPIO 레벨을 읽고, 30ms 이상 유지된 상태를 확정합니다. 커널 tick과 부하에 따라 주기는 길어질 수 있습니다.
- 안정된 누름마다 이벤트 하나를 전달하며 길게 눌러도 반복되지 않습니다.
- 기본 GPIO 드라이버의 상위 IRQ를 등록하거나 변경하지 않습니다.
- 모듈 제거 시 입력 확인 작업을 취소한 뒤 자원을 해제합니다.

## 인터페이스

장치 경로는 `/dev/button`입니다.

`read(fd, &event, 1)`로 바이너리 이벤트 1~6을 받습니다. 이벤트가 없으면 대기하고 `O_NONBLOCK`이면 `EAGAIN`입니다. FIFO는 32개이며 가득 차면 새 이벤트를 버립니다. 입력 소비자는 하나로 구성하세요.

`test_mode=1`에서는 GPIO를 사용하지 않고 `write()`로 바이너리 이벤트 1~6을 주입할 수 있습니다. 일반 모드의 쓰기는 `EPERM`입니다. check 스크립트는 실제 버튼을 읽는 일반 모드를 사용합니다.

## 빌드 및 확인

`scripts/button_build.sh`는 빌드 PC에서, `scripts/button_check.sh`는 Raspberry Pi에서 실행합니다. 셸 함수를 사용하지 않습니다.

Button 예제와 같은 분리형 작업 경로를 사용합니다.

- 빌드 환경: `~/linux/envsetup`
- 드라이버: `~/term_project/driver/button`
- Pi 전송 위치: `/home/pi/driver/button.ko`
- 기본 Pi 주소: `192.168.200.100`, 사용자: `pi`

저장소의 `driver/` 내용을 위 드라이버 디렉터리에 준비하고 Pi에 `/home/pi/driver` 디렉터리를 먼저 만들어 둡니다. 실행 중인 Pi 커널과 일치하는 빌드 트리를 사용합니다.

```sh
# 저장소의 button 디렉터리에서 실행: 드라이버 빌드 및 전송
bash scripts/button_build.sh

# 주소 또는 프로젝트 경로 변경 예시
RASPBERRY_PI_IP=192.168.200.101 PROJECT_ROOT=~/term_project bash scripts/button_build.sh

# check 스크립트도 Pi에 복사
scp scripts/button_check.sh pi@192.168.200.100:/home/pi/

# Raspberry Pi에서 실행
bash /home/pi/button_check.sh
```

`KDIR` 환경 변수로 커널 빌드 경로를 지정할 수 있으며 기본값은 `~/linux`입니다.
Pi에서 저장소를 직접 빌드하려면 모듈 디렉터리에서 `make -C driver`를 실행한 뒤 생성된 `button.ko`를 `/home/pi/driver/`로 복사합니다.

check 스크립트는 모듈 적재, `lsmod`, 장치 파일, 커널 로그 확인 후 직접 입출력을 수행합니다. 종료 시 모듈을 제거합니다. 이미 적재된 모듈은 자동으로 제거하지 않고 `insmod` 단계에서 중단합니다.

원하는 버튼을 총 6번 누르면 이벤트 번호를 한 줄씩 출력하고 종료합니다. 일찍 끝내려면 Ctrl+C를 누릅니다.

별도의 `test/` 폴더나 테스트 실행 파일은 사용하지 않습니다. 스크립트 성공만으로 실제 배선·점등·소리가 검증되지는 않으므로 회로를 연결해 확인하세요.
네 모듈은 같은 GPIO 기능 선택 레지스터를 수정하므로 순서대로 적재하고, 사용 중인 핀을 다른 프로그램에서 재설정하지 마세요.
