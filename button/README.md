# Button

2층 엘리베이터 프로젝트의 Push Button 커널 디바이스 드라이버입니다. 엘리베이터 안(IN)의 1·2층 선택 및 문 열림·닫힘 버튼과 1층(OUT1), 2층(OUT2) 홀의 호출 버튼을 처리합니다. GPIO 인터럽트를 통해 버튼 입력을 감지하고 이벤트 번호를 응용 프로그램에 전달합니다.

## 폴더 구성

| 경로 | 내용 |
|---|---|
| `driver/` | 커널 모듈 `button.c`, `Makefile` |
| `test/` | 키보드로 가상 버튼 이벤트를 입력하고 반환값을 확인하는 단독 시연 프로그램 `button.c`, `Makefile` |
| `scripts/button_check.sh` | Raspberry Pi에서 모듈 적재, 가상 이벤트 테스트 및 제거를 점검하는 스크립트 |
| `.gitignore` | 컴파일 결과물 등 Git 추적 제외 설정 |

## 하드웨어 연결

GPIO는 레지스터를 직접 제어하며 gpiod, WiringPi, 커널 기존 GPIO 드라이버 API는 사용하지 않습니다.

| 신호 | GPIO | 헤더 핀 | 이벤트 번호 |
|---|---:|---:|---:|
| IN – 1층 선택 | 5 | 29 | 1 |
| IN – 2층 선택 | 6 | 31 | 2 |
| IN – 문 열림 | 12 | 32 | 3 |
| IN – 문 닫힘 | 16 | 36 | 4 |
| OUT1 – 상행 호출 | 13 | 33 | 5 |
| OUT2 – 하행 호출 | 26 | 37 | 6 |

Push Button은 총 6개를 사용합니다. 각 버튼의 한쪽은 해당 GPIO에, 반대쪽은 공통 GND에 연결합니다. BCM2711의 내부 Pull-up 저항을 활성화하여 버튼을 누르지 않았을 때 HIGH(1), 눌렀을 때 LOW(0)가 되도록 설정합니다. HIGH에서 LOW로 바뀌는 Falling Edge에서 인터럽트가 발생합니다. 설계서의 GPIO 핀 배치에는 외부 Pull-up 저항이 명시되어 있으나, 현재 드라이버는 내부 Pull-up을 사용하므로 외부 저항을 생략할 수 있습니다. 외부 Pull-up을 사용할 경우 각 GPIO와 3.3V 사이에 별도의 10kΩ 저항을 연결합니다. GPIO에 5V를 직접 연결하지 않습니다.

Raspberry Pi 4B의 GPIO 물리 주소 `0xFE200000`을 `ioremap()`으로 매핑하여 다음 레지스터를 사용합니다.

| 레지스터 | Offset | 용도 |
|---|---|---|
| GPFSEL0 | `0x00` | GPIO5, GPIO6 입력 설정 |
| GPFSEL1 | `0x04` | GPIO12, GPIO13, GPIO16 입력 설정 |
| GPFSEL2 | `0x08` | GPIO26 입력 설정 |
| GPEDS0 | `0x40` | GPIO 이벤트 확인 및 초기화 |
| GPFEN0 | `0x58` | Falling Edge 감지 설정 |
| GPPUPPDN0 | `0xE4` | GPIO5, GPIO6, GPIO12, GPIO13 Pull-up 설정 |
| GPPUPPDN1 | `0xE8` | GPIO16, GPIO26 Pull-up 설정 |

## 동작 방식

모듈 인자 `test_mode`를 사용하여 일반 모드와 테스트 모드를 선택합니다. 기본값은 0이며 모듈 적재 시에만 설정할 수 있습니다.

### 일반 모드

모듈을 적재하면 `/dev/button`을 생성하고 BCM2711 환경인지 확인합니다. Device Tree의 `brcm,bcm2711-gpio` 노드에서 첫 번째 GPIO IRQ를 가져와 `request_irq()`로 인터럽트 핸들러를 등록합니다. `IRQF_NO_AUTOEN`으로 등록한 뒤 버튼 6개를 입력 모드 및 Pull-up으로 설정하고 `enable_irq()`로 인터럽트를 활성화합니다.

버튼을 누르면 `button_irq_handler()`에서 GPEDS0와 `BUTTON_MASK`를 이용해 발생한 이벤트를 확인합니다. 해당 이벤트 비트를 초기화한 뒤 버튼 번호를 FIFO에 저장하고 Semaphore를 증가시킵니다.

`read()`는 이벤트가 없으면 Semaphore에서 대기합니다. 버튼 입력이 들어오면 FIFO에서 이벤트 번호 1바이트를 꺼내 `copy_to_user()`로 응용 프로그램에 전달합니다. FIFO는 최대 32개의 이벤트를 저장하며 Spinlock으로 동시 접근을 보호합니다. FIFO가 가득 차면 새 이벤트는 버려집니다.

### 테스트 모드

2차 면담에서는 실제 회로를 구성하지 않고 `test_mode=1`로 모듈을 적재하여 테스트 프로그램으로 가상 버튼 입력을 검증합니다. 테스트 모드에서는 GPIO 레지스터 매핑, 핀 설정 및 실제 IRQ 등록을 생략합니다.

테스트 프로그램에서 1~6 중 하나를 입력하면 해당 번호를 1바이트 정수값으로 `/dev/button`에 `write()`합니다. 드라이버의 `button_write()`는 입력값을 확인하고 기존 `button_event()`를 호출하여 FIFO에 저장하고 Semaphore를 증가시킵니다. 이후 `read()`를 통해 동일한 이벤트 번호가 반환되는지 확인합니다.

일반 모드와 테스트 모드는 이벤트 저장 및 전달 로직을 공유합니다. 테스트 모드는 실제 GPIO 신호나 인터럽트 발생을 검증하지 않습니다.

| 인터페이스 | 의미 |
|---|---|
| `open("/dev/button", O_RDONLY)` | 버튼 디바이스 열기 |
| `read(fd, &event, 1)` | 버튼 입력 대기 및 이벤트 번호 1바이트 전달 |
| `O_NONBLOCK` | 이벤트가 없으면 `EAGAIN` 반환 |
| `close(fd)` | 버튼 디바이스 닫기 |
| 모듈 인자 `test_mode` | 0: 일반 모드(기본값), 1: 테스트 모드  |
| `write(fd, &event, 1)` | 테스트 모드에서 가상 이벤트 주입  |

정상적으로 이벤트를 읽으면 `read()`는 1을 반환하며 실제 버튼 번호는 `event`에 저장됩니다. 이벤트 번호는 ASCII 문자가 아닌 1~6의 정수값입니다. 길이가 0이면 0을 반환합니다. `write()`는 테스트 모드에서만 허용하고 1바이트의 1~6 값만 받습니다. 잘못된 길이 또는 번호는 `-EINVAL`, 일반 모드에서의 쓰기는 `-EPERM`, FIFO가 가득 찬 경우 `-ENOSPC`를 반환합니다. `ioctl()`은 사용하지 않습니다.

버튼 모듈은 입력 전달만 담당하며 층 이동, 문 개폐 및 호출 순서 판단은 통합 응용 프로그램에서 처리합니다. 여러 프로세스가 동시에 읽으면 이벤트를 나누어 소비하므로 통합 앱에서는 하나의 프로세스가 `/dev/button`을 읽고 이벤트를 분배하도록 구성합니다.

```c
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void) {
    int fd = open("/dev/button", O_RDONLY);
    unsigned char event;

    if (fd < 0) {
        perror("open");
        return 1;
    }

    while (read(fd, &event, 1) == 1)
        printf("Button event: %u\n", (unsigned int)event);

    close(fd);
    return 0;
}
```

## 빌드 (Raspberry Pi 4B, 커널 6.18)

직접 빌드한 커널로 부팅한 상태에서 실행 중인 커널과 일치하는 빌드 디렉터리를 사용합니다. 저장소 루트에서 다음 명령을 실행합니다.

```sh
cd button
make -C driver
make -C test
```

## 시연 (2차 면담)

실제 버튼 회로를 연결하지 않고 테스트 프로그램으로 6개 버튼에 대한 가상 입력과 이벤트 반환을 검증합니다. 테스트 실행 파일은 `test/button`입니다. 아래 출력은 예상 결과입니다.

```sh
sudo insmod driver/button.ko test_mode=1
sudo dmesg | tail -20
ls -l /dev/button
sudo ./test/button
```

테스트 프로그램에서는 1~6을 입력하여 버튼 이벤트를 발생시키고 `read()`로 반환되는 값을 확인합니다. 0을 입력하면 종료합니다.

예상 출력:

```text
Button Test Mode
1: IN: Floor 1
2: IN: Floor 2
3: IN: Door Open
4: IN: Door Close
5: OUT1: Up
6: OUT2: Down
0: Exit

Select: 1
[TX] Event 1
[RX] Event 1 - IN: Floor 1
Select: 5
[TX] Event 5
[RX] Event 5 - OUT1: Up
Select: 0
```

테스트 모드의 자동 점검은 아래 명령으로 실행합니다. 별도 테스트 프로그램이 동시에 `/dev/button`을 사용하지 않는 상태에서 실행해야 합니다. 스크립트는 빌드, 모듈 적재, 자동 점검 및 제거를 수행합니다. 이미 모듈이 적재된 경우 중단하며, 스크립트가 적재한 모듈은 오류가 발생해도 제거를 시도합니다.

```sh
# 수동 시연을 종료하고 모듈을 제거한 뒤 실행
sudo rmmod button
sudo bash scripts/button_check.sh
```

자동 점검은 빈 FIFO의 `EAGAIN`, 유효하지 않은 이벤트 및 길이의 `EINVAL`, 32개 이벤트 저장과 초과 입력의 `ENOSPC`, FIFO 순서, 별도 프로세스의 Blocking read 깨우기를 검사합니다. 이미 테스트 모드로 적재한 상태에서는 `sudo timeout 15s ./test/button --check`로 자동 점검만 실행할 수 있습니다.

실제 GPIO 입력과 IRQ, 접점 떨림은 최종 회로 구성 후 검증합니다.

빌드 결과물을 정리하려면 다음 명령을 실행합니다.

```sh
make -C driver clean
make -C test clean
```

일반 모드에서는 모듈 제거 시 Falling Edge 감지를 비활성화하고 IRQ 및 GPIO 매핑을 해제합니다. 테스트 모드에서는 이러한 하드웨어 자원을 등록하지 않으므로 디바이스 및 클래스만 해제합니다.

## 실제 회로 시연

테스트 모듈을 제거한 뒤 일반 모드로 적재합니다. 실제 버튼 입력은 `--listen`으로 확인합니다.

```sh
make -C driver
make -C test
sudo insmod driver/button.ko test_mode=0
sudo ./test/button --listen
# Ctrl+C로 테스트 프로그램 종료 후
sudo rmmod button
```

## 현재 상태

일반 모드와 가상 버튼 테스트 모드, 테스트 프로그램 및 자동 점검 스크립트를 구현했습니다. Debian AMD64 Linux 6.12.107 커널 헤더에서 `W=1`로 모듈을 빌드했고 테스트 프로그램은 `-Wall -Wextra -Werror`로 컴파일했습니다. 스크립트의 Bash 문법 검사도 통과했습니다. Raspberry Pi 4B 커널 6.18에서의 빌드, 모듈 적재, 자동 점검의 실제 실행 및 GPIO 입력 검증은 아직 수행하지 않았습니다.

일반 모드는 기존 실습 코드와 같이 GPIO 컨트롤러의 상위 IRQ를 직접 등록하므로 기존 Linux GPIO 드라이버가 점유한 환경에서는 `request_irq()`가 실패할 수 있습니다. 테스트 모드는 실제 IRQ나 GPIO 레지스터를 사용하지 않으므로 물리 버튼 동작을 검증하는 것은 아닙니다. 기존 코드 형식을 유지하기 위해 `volatile uint32_t` 방식의 직접 레지스터 접근을 유지했으며 표준 MMIO 접근 함수 사용 및 GPIO 자원 소유권 조율은 별도 개선 사항입니다. Debounce를 구현하지 않았으므로 실제 버튼 입력에서는 접점 떨림에 따른 중복 이벤트가 발생할 수 있습니다.
