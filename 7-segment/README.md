# 7 Segment Driver

## 1. 기능

- Raspberry Pi 4B 기반 7 Segment 디바이스 드라이버
- GPIO 레지스터 직접 제어
- 74HC595 Shift Register를 이용한 숫자 출력
- 엘리베이터 현재 층 표시
- 내부(IN), 1층 외부(OUT1), 2층 외부(OUT2) 동시 출력

## 2. GPIO Pin

| GPIO (BCM) | Physical Pin | Function |
|---|---|---|
| GPIO 17 | 11 | DS (Serial Data) |
| GPIO 18 | 12 | ST_CP (Latch Clock) |
| GPIO 27 | 13 | SH_CP (Shift Clock) |

## 3. Device Interface

- Device: `/dev/7segment`
- 입력 형식: 1바이트 정수 (uint8_t)
- 입력값 1: 1층 출력
- 입력값 2: 2층 출력

## 4. 동작 방식

- 초기 상태는 1층으로 설정한다.
- 목적 층을 입력받아 상승 및 하강을 판단한다.
- 목적 층에 도착하면 현재 층을 갱신한다.
- 내부 및 외부 7 Segment에 동일한 현재 층을 출력한다.

## 5. 실행 방법

7-segment 디렉토리에서 다음 명령어를 실행한다.

### 모듈 등록

```bash
bash scripts/load.sh
```

### 테스트 프로그램 컴파일

```bash
gcc test/sseg_test.c -o test/sseg_test
```

### 테스트 프로그램 실행

```bash
sudo ./test/sseg_test
```

### 모듈 해제

```bash
bash scripts/unload.sh
```

- Push Button을 이용한 층 선택 및 호출
- Dot Matrix를 이용한 이동 방향 및 문 상태 표시
- Active Buzzer를 이용한 도착 알림
