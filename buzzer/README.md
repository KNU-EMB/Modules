# Active Buzzer Driver

## 1. 기능

- Raspberry Pi 4B 기반 Active Buzzer 디바이스 드라이버
- GPIO 레지스터 직접 제어
- 엘리베이터 목적 층 도착 알림
- write()를 이용한 부저 ON/OFF 제어

## 2. GPIO Pin

| GPIO (BCM) | Physical Pin | Function |
|---|---|---|
| GPIO 22 | 15 | Active Buzzer ON/OFF |

## 3. Device Interface

- Device: `/dev/buzzer`
- 입력 형식: 1바이트 정수 (uint8_t)
- 입력값 1: Buzzer ON
- 입력값 0: Buzzer OFF

## 4. 동작 방식

- 초기 상태에서는 부저를 OFF 상태로 설정한다.
- 엘리베이터가 목적 층에 도착하면 응용 프로그램에서 1을 전달한다.
- 0.5초 동안 부저를 작동시킨다.
- 응용 프로그램에서 0을 전달하여 부저를 정지시킨다.

## 5. 실행 방법

buzzer 디렉토리에서 다음 명령어를 실행한다.

### 모듈 등록

```bash
bash scripts/load.sh
```

### 테스트 프로그램 컴파일

```bash
gcc test/buzzer_test.c -o test/buzzer_test
```

### 테스트 프로그램 실행

```bash
sudo ./test/buzzer_test
```

### 모듈 해제

```bash
bash scripts/unload.sh
```
