# Dot-Matrix

Raspberry Pi 4B(BCM2711)용 2층 엘리베이터 Dot-Matrix 드라이버입니다. GPIO 레지스터를 직접 제어합니다.

| 신호 | BCM GPIO | 물리 핀 |
|---|---:|---:|
| DS | 23 | 16 |
| SH_CP | 24 | 18 |
| ST_CP | 25 | 22 |

74HC595 6개를 U4(IN 행) → U5(IN 열) → U6(OUT1 행) → U7(OUT1 열) → U8(OUT2 행) → U9(OUT2 열) 순서로 연결합니다. 행 칩 Q0~Q7은 R1~R8, 열 칩 Q0~Q7은 1kΩ 저항을 거쳐 C1~C8에 연결합니다. 788BS는 행 HIGH·열 LOW인 점이 켜집니다.

788BS 핀 번호는 행이 9, 14, 8, 12, 1, 7, 2, 5이고 열이 13, 3, 4, 10, 6, 11, 15, 16입니다. 실제 부품의 극성과 핀 배치를 확인하세요.

## 동작 방식

- hrtimer가 약 1ms마다 다음 행을 표시합니다.
- 세 화면의 행·열 데이터 48비트를 보낸 뒤 한 번 래치합니다.
- write는 화면 버퍼만 바꾸므로 앱이 대기하는 동안에도 표시가 유지됩니다.
- 모듈 제거 시 타이머를 취소하고 화면을 끕니다.

## 인터페이스

장치 경로는 `/dev/dot-matrix`입니다. 소스와 빌드 파일은 `dot-matrix.c`, `dot-matrix.ko`이며, 커널 내부 모듈 이름(`lsmod`, `rmmod`)은 `dot_matrix`입니다.

| 명령 | 의미 |
|---|---|
| write 8바이트 | 세 화면에 같은 그림 |
| write 24바이트 | IN·OUT1·OUT2 순서의 개별 그림 |
| DOT_MATRIX_CLEAR | 전체 끄기 |
| DOT_MATRIX_FILL | 전체 켜기 |

한 바이트는 한 행이며 bit7이 왼쪽 점입니다. ioctl 상수는 `driver/dot-matrix.c` 안에 정의되어 있습니다. 잘못된 길이는 `EINVAL`, 알 수 없는 ioctl은 `ENOTTY`, 사용자 메모리 오류는 `EFAULT`입니다.

## 빌드 및 확인

`scripts/dot-matrix_build.sh`는 빌드 PC에서, `scripts/dot-matrix_check.sh`는 Raspberry Pi에서 실행합니다. 셸 함수를 사용하지 않습니다.

Button 예제와 같은 분리형 작업 경로를 사용합니다.

- 빌드 환경: `~/linux/envsetup`
- 드라이버: `~/term_project/driver/dot-matrix`
- Pi 전송 위치: `/home/pi/driver/dot-matrix.ko`
- 기본 Pi 주소: `192.168.200.100`, 사용자: `pi`

저장소의 `driver/` 내용을 위 드라이버 디렉터리에 준비하고 Pi에 `/home/pi/driver` 디렉터리를 먼저 만들어 둡니다. 실행 중인 Pi 커널과 일치하는 빌드 트리를 사용합니다.

```sh
# 저장소의 dot-matrix 디렉터리에서 실행: 드라이버 빌드 및 전송
bash scripts/dot-matrix_build.sh

# 주소 또는 프로젝트 경로 변경 예시
RASPBERRY_PI_IP=192.168.200.101 PROJECT_ROOT=~/term_project bash scripts/dot-matrix_build.sh

# check 스크립트도 Pi에 복사
scp scripts/dot-matrix_check.sh pi@192.168.200.100:/home/pi/

# Raspberry Pi에서 실행
bash /home/pi/dot-matrix_check.sh
```

`KDIR` 환경 변수로 커널 빌드 경로를 지정할 수 있으며 기본값은 `~/linux`입니다.
Pi에서 저장소를 직접 빌드하려면 모듈 디렉터리에서 `make -C driver`를 실행한 뒤 생성된 `dot-matrix.ko`를 `/home/pi/driver/`로 복사합니다.

check 스크립트는 모듈 적재, `lsmod`, 장치 파일, 커널 로그 확인 후 직접 입출력을 수행합니다. 종료 시 모듈을 제거합니다. 이미 적재된 모듈은 자동으로 제거하지 않고 `insmod` 단계에서 중단합니다.

세 화면에 상승 화살표와 하강 화살표가 각각 2초간 표시된 뒤 꺼지는지 확인합니다. PC 시뮬레이션은 `bash sim/run_sim.sh`로 실행할 수 있습니다.

별도의 `test/` 폴더나 테스트 실행 파일은 사용하지 않습니다. 스크립트 성공만으로 실제 배선·점등·소리가 검증되지는 않으므로 회로를 연결해 확인하세요.
네 모듈은 같은 GPIO 기능 선택 레지스터를 수정하므로 순서대로 적재하고, 사용 중인 핀을 다른 프로그램에서 재설정하지 마세요.
