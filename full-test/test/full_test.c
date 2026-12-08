/*
 * full_test.c - 2층 엘리베이터 전체 회로 테스트
 *
 * 팀 드라이버 4개(button, buzzer, 7segment, elev_dot)를 함께 열어 회로 전체를 확인한다.
 * 드라이버가 거절해야 하는 입력은 자동으로 판정하고, 눈이나 귀로 봐야 하는 항목은
 * 기대하는 모습을 출력한 뒤 사람이 Enter(맞음) 또는 n(다름)으로 답한다.
 *
 * 사용법: sudo ./full_test [all|7seg|dot|buzzer|button|scenario] [--auto]
 *   --auto  질문 없이 진행, 눈이나 귀로 볼 항목은 LOOK으로 기록
 *           (stdin이 터미널이 아니면 자동으로 켜짐)
 * 종료 코드: 0 = FAIL 없음, 1 = FAIL 있음, 2 = 사용법 오류
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include "elev_dot.h"

#define SSEG_DEV      "/dev/7segment"
#define BUZZER_DEV    "/dev/buzzer"
#define BUTTON_DEV    "/dev/button"
#define BUTTON_PARAM  "/sys/module/button/parameters/test_mode"

/* 7-segment.c 안에만 정의된 ioctl 번호 (같은 값을 다시 적음) */
#define SSEG_MAGIC      0xBC
#define SSEG_SET_ALL    _IO(SSEG_MAGIC, 0)
#define SSEG_CLEAR_ALL  _IO(SSEG_MAGIC, 1)
#define SSEG_CHIPS      3       /* U1(IN) -> U2(OUT1) -> U3(OUT2) */

#define BTN_WAIT_MS     10000   /* 버튼 하나를 기다리는 시간 */
#define BTN_BOUNCE_MS   300     /* 첫 입력 뒤 떨림을 세는 시간 */
#define CALL_WAIT_MS    20000   /* 시나리오에서 호출을 기다리는 시간 */

enum { PASS, FAIL, SKIP, LOOK };
static const char *const KIND[] = { "PASS", "FAIL", "SKIP", "LOOK" };

struct result {
    char name[80];
    int kind;
    char note[256];
};

static struct result results[96];
static int nresults;
static int auto_mode;

static int sseg_fd = -1, dot_fd = -1, buz_fd = -1, btn_fd = -1;

static const uint8_t PIC_UP[8]    = { 0x18, 0x3C, 0x7E, 0xDB, 0x18, 0x18, 0x18, 0x00 };
static const uint8_t PIC_DOWN[8]  = { 0x00, 0x18, 0x18, 0x18, 0xDB, 0x7E, 0x3C, 0x18 };
static const uint8_t PIC_F[8]     = { 0x7E, 0x40, 0x40, 0x7C, 0x40, 0x40, 0x40, 0x00 };
static const uint8_t PIC_BLANK[8] = { 0 };
static const uint8_t DOOR_PANEL[4] = { 0xFF, 0xE7, 0xC3, 0x81 };

static const struct {
    const char *name;
    int gpio;
    int pin;
} BTN[7] = {
    { "?", 0, 0 },
    { "IN 1층", 5, 29 },
    { "IN 2층", 6, 31 },
    { "IN 문 열림", 12, 32 },
    { "IN 문 닫힘", 16, 36 },
    { "OUT1 ▲ 호출", 13, 33 },
    { "OUT2 ▼ 호출", 26, 37 },
};

/* ------------------------------------------------------------ 결과 기록 */

static void record(const char *name, int kind, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

static void record(const char *name, int kind, const char *fmt, ...)
{
    struct result *r;
    va_list ap;

    if (nresults >= (int)(sizeof(results) / sizeof(results[0])))
        return;
    r = &results[nresults++];
    snprintf(r->name, sizeof(r->name), "%s", name);
    r->kind = kind;
    va_start(ap, fmt);
    vsnprintf(r->note, sizeof(r->note), fmt, ap);
    va_end(ap);
    printf("   [%s] %s%s%s\n", KIND[kind], name, r->note[0] ? ": " : "", r->note);
}

static void ok(const char *name)
{
    record(name, PASS, "%s", "");
}

/* 실패해야 하는 호출: ret == -1이고 errno가 want면 PASS */
static void expect_err(const char *name, ssize_t ret, int err, int want)
{
    if (ret == -1 && err == want)
        record(name, PASS, "%s (기대대로 거절)", strerror(want));
    else if (ret == -1)
        record(name, FAIL, "기대 %s, 실제 %s", strerror(want), strerror(err));
    else
        record(name, FAIL, "기대 %s, 실제로는 성공 (반환 %zd)", strerror(want), ret);
}

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

static void section(const char *title)
{
    printf("\n==== %s\n", title);
}

static void step(const char *what)
{
    printf("\n-- %s\n", what);
}

/* 눈이나 귀로 확인하는 항목. 자동 모드면 2초 보여 주고 LOOK으로 남김 */
static void ask(const char *name, const char *expect, const char *hint)
{
    char line[64];

    printf("   보여야 할 것: %s\n", expect);
    if (!auto_mode) {
        printf("   맞으면 Enter, 다르면 n 입력 후 Enter > ");
        fflush(stdout);
        if (fgets(line, sizeof(line), stdin)) {
            if (line[0] == 'n' || line[0] == 'N')
                record(name, FAIL, "확인할 곳: %s", hint);
            else
                ok(name);
            return;
        }
        printf("\n   (입력이 끝나서 이후는 자동 모드)\n");
        auto_mode = 1;
    }
    sleep_ms(2000);
    record(name, LOOK, "%s", expect);
}

/* 장치 열기. 이미 열려 있으면 그대로 씀 */
static int need(int *fd, const char *path, int flags, const char *what)
{
    char name[80];

    if (*fd >= 0)
        return 0;
    snprintf(name, sizeof(name), "%s 열기", what);
    *fd = open(path, flags);
    if (*fd < 0) {
        record(name, FAIL, "%s: %s (모듈 적재, sudo 확인)", path, strerror(errno));
        return -1;
    }
    record(name, PASS, "%s", path);
    return 0;
}

/* ------------------------------------------------------------ 7세그먼트 */

static int sseg_put(uint8_t v)
{
    return write(sseg_fd, &v, 1) == 1 ? 0 : -1;
}

/* write 한 번 = 칩 하나 분량(8비트). 먼저 쓴 값이 체인 끝(OUT2)까지 밀려감 */
static int sseg_chain(uint8_t out2, uint8_t out1, uint8_t in)
{
    if (sseg_put(out2) < 0 || sseg_put(out1) < 0 || sseg_put(in) < 0) {
        record("7세그 write", FAIL, "%s", strerror(errno));
        return -1;
    }
    return 0;
}

/* ioctl도 칩 하나 분량이라 칩 수만큼 반복 */
static int sseg_all(unsigned long cmd)
{
    int i;

    for (i = 0; i < SSEG_CHIPS; i++) {
        if (ioctl(sseg_fd, cmd) < 0) {
            record("7세그 ioctl", FAIL, "%s", strerror(errno));
            return -1;
        }
    }
    return 0;
}

static void test_sseg(void)
{
    static const char chain_hint[] =
        "2가 다른 자리에 나오면 판 사이 노랑 선 (칩 9번 Q7' -> 다음 칩 14번 DS) 순서";
    uint8_t v, two[2] = { 1, 1 };
    ssize_t r;
    int e;

    section("7세그먼트: /dev/7segment, GPIO17 DS, GPIO27 SH_CP, GPIO18 ST_CP, 칩 U1(IN) -> U2(OUT1) -> U3(OUT2)");
    if (need(&sseg_fd, SSEG_DEV, O_WRONLY, "7세그") < 0)
        return;

    step("잘못된 입력 거절 (드라이버는 1바이트, 값 1과 2만 받음)");
    v = 0;
    r = write(sseg_fd, &v, 1);
    e = errno;
    expect_err("7세그 값 0", r, e, EINVAL);
    v = 3;
    r = write(sseg_fd, &v, 1);
    e = errno;
    expect_err("7세그 값 3", r, e, EINVAL);
    r = write(sseg_fd, two, sizeof(two));
    e = errno;
    expect_err("7세그 2바이트", r, e, EINVAL);

    step("세그먼트 전부 켜기 (ioctl SET_ALL을 칩 수만큼 3번)");
    if (sseg_all(SSEG_SET_ALL) == 0)
        ask("7세그 전부 켜기", "세 개 모두 8 (a~g 7칸 전부, 점 dp는 연결 안 함)",
            "꺼진 칸은 그 칸의 칩 출력 -> 1kΩ -> 세그먼트 핀, 하나가 통째로 꺼지면 그 판의 칩 VCC, GND와 COM -> GND");

    step("전부 끄기 (ioctl CLEAR_ALL 3번)");
    if (sseg_all(SSEG_CLEAR_ALL) == 0)
        ask("7세그 전부 끄기", "세 개 모두 꺼짐",
            "남는 칸은 그 세그먼트 줄이 3V3이나 다른 줄에 닿았는지");

    step("칩 순서 (write 3번, 먼저 쓴 값이 OUT2까지 밀려감)");
    if (sseg_chain(1, 1, 2) == 0)
        ask("7세그 IN 자리", "IN(판 1)만 2, OUT1과 OUT2는 1", chain_hint);
    if (sseg_chain(1, 2, 1) == 0)
        ask("7세그 OUT1 자리", "OUT1(판 2)만 2, IN과 OUT2는 1", chain_hint);
    if (sseg_chain(2, 1, 1) == 0)
        ask("7세그 OUT2 자리", "OUT2(판 3)만 2, IN과 OUT1은 1", chain_hint);

    step("세 곳 모두 현재 층 1 (엘리베이터 시작 상태, write 3번)");
    if (sseg_chain(1, 1, 1) == 0)
        ask("7세그 세 곳 같은 층", "세 개 모두 1", "1은 b, c 두 칸만 켜짐. 다른 칸이 켜지면 Q 출력과 세그먼트 순서");
}

/* ------------------------------------------------------------ 도트매트릭스 */

static int dot_write_n(const void *buf, size_t n)
{
    ssize_t r = write(dot_fd, buf, n);

    if (r != (ssize_t)n) {
        record("도트 write", FAIL, "%s", r < 0 ? strerror(errno) : "길이가 다름");
        return -1;
    }
    return 0;
}

/* 8바이트 = 세 매트릭스에 같은 그림 */
static int dot_show(const uint8_t pic[8])
{
    return dot_write_n(pic, ELEV_DOT_ROWS);
}

/* 24바이트 = [IN, OUT1, OUT2] 각각 다른 그림 */
static int dot_show3(const uint8_t in[8], const uint8_t out1[8], const uint8_t out2[8])
{
    uint8_t buf[ELEV_DOT_MAX * ELEV_DOT_ROWS];

    memcpy(buf, in, ELEV_DOT_ROWS);
    memcpy(buf + ELEV_DOT_ROWS, out1, ELEV_DOT_ROWS);
    memcpy(buf + 2 * ELEV_DOT_ROWS, out2, ELEV_DOT_ROWS);
    return dot_write_n(buf, sizeof(buf));
}

static int dot_cmd(unsigned long cmd)
{
    if (ioctl(dot_fd, cmd) < 0) {
        record("도트 ioctl", FAIL, "%s", strerror(errno));
        return -1;
    }
    return 0;
}

static void test_dot(void)
{
    static const char where_hint[] =
        "다른 매트릭스에 나오면 판 사이 노랑 선 (열 칩 9번 Q7' -> 다음 판 행 칩 14번 DS) 순서";
    uint8_t frame[8], three[3] = { 0x18, 0x3C, 0x7E };
    ssize_t r;
    int fd2, e, row, col;

    section("도트매트릭스: /dev/elev_dot, GPIO23 DS, GPIO24 SH_CP, GPIO25 ST_CP, 칩 U4~U9 (매트릭스마다 행 칩 + 열 칩)");
    if (need(&dot_fd, ELEV_DOT_DEV, O_WRONLY, "도트") < 0)
        return;

    step("드라이버 규칙 (한 번에 한 프로그램만 열기, write는 8 또는 24바이트)");
    fd2 = open(ELEV_DOT_DEV, O_WRONLY);
    e = errno;
    expect_err("도트 두 번째 열기", fd2, e, EBUSY);
    if (fd2 >= 0)
        close(fd2);
    r = write(dot_fd, three, sizeof(three));
    e = errno;
    expect_err("도트 3바이트", r, e, EINVAL);

    step("전부 켜기 (ioctl FILL)");
    if (dot_cmd(ELEV_DOT_FILL) == 0)
        ask("도트 전부 켜기", "세 매트릭스 모두 64점 전부 (한 행씩 번갈아 켜서 조금 어두울 수 있음)",
            "가로줄이 꺼지면 행 칩 -> R 핀 (갈색), 세로줄이 꺼지면 열 칩 -> 1kΩ -> C 핀 (보라), "
            "매트릭스 하나가 통째로 꺼지면 그 판의 칩 전원과 노랑, 파랑, 초록 선");

    step("전부 끄기 (ioctl CLEAR)");
    if (dot_cmd(ELEV_DOT_CLEAR) == 0)
        ask("도트 전부 끄기", "세 매트릭스 모두 꺼짐", "켜진 점이 남으면 그 R 또는 C 핀이 다른 줄에 닿았는지");

    step("한 줄씩 훑기: 가로줄 위 -> 아래, 그다음 세로줄 왼쪽 -> 오른쪽 (세 개 동시에)");
    for (row = 0; row < 8; row++) {
        memset(frame, 0, sizeof(frame));
        frame[row] = 0xFF;
        if (dot_show(frame) < 0)
            return;
        sleep_ms(300);
    }
    for (col = 0; col < 8; col++) {
        memset(frame, 0x80 >> col, sizeof(frame));
        if (dot_show(frame) < 0)
            return;
        sleep_ms(300);
    }
    dot_cmd(ELEV_DOT_CLEAR);
    ask("도트 줄 순서", "가로줄이 위에서 아래로 8칸, 세로줄이 왼쪽에서 오른쪽으로 8칸, 빠지는 줄 없음",
        "순서가 뒤섞이면 R1~R8 또는 C1~C8 핀 순서, 건너뛰는 줄은 그 줄 배선, 가로와 세로가 바뀌면 행 칩과 열 칩이 바뀜");

    step("방향 확인용 글자 F (세 개 같은 그림, 8바이트 write)");
    if (dot_show(PIC_F) == 0)
        ask("도트 F 방향", "세 개 모두 F가 똑바로 (세로 획이 왼쪽, 가로 획이 위와 가운데)",
            "좌우로 뒤집히면 C1~C8 순서가 반대, 위아래로 뒤집히면 R1~R8 순서가 반대");

    step("매트릭스 자리 (24바이트 write: IN, OUT1, OUT2 순서)");
    if (dot_show3(PIC_UP, PIC_BLANK, PIC_BLANK) == 0)
        ask("도트 IN 자리", "IN(판 1)에만 ▲", where_hint);
    if (dot_show3(PIC_BLANK, PIC_UP, PIC_BLANK) == 0)
        ask("도트 OUT1 자리", "OUT1(판 2)에만 ▲", where_hint);
    if (dot_show3(PIC_BLANK, PIC_BLANK, PIC_UP) == 0)
        ask("도트 OUT2 자리", "OUT2(판 3)에만 ▲", where_hint);

    step("세 곳 같은 그림 ▼ (8바이트 write)");
    if (dot_show(PIC_DOWN) == 0)
        ask("도트 세 곳 ▼", "세 개 모두 ▼", "하나만 다르면 그 판의 칩 두 개 배선");
    dot_cmd(ELEV_DOT_CLEAR);
}

/* ------------------------------------------------------------ 부저 */

static int buz_set(uint8_t v)
{
    if (write(buz_fd, &v, 1) != 1) {
        record("부저 write", FAIL, "%s", strerror(errno));
        return -1;
    }
    return 0;
}

static void beep(int ms)
{
    if (buz_set(1) == 0) {
        sleep_ms(ms);
        buz_set(0);
    }
}

static void test_buzzer(void)
{
    uint8_t v = 2, two[2] = { 1, 0 };
    ssize_t r;
    int e, i;

    section("부저: /dev/buzzer, GPIO22 -> 1kΩ -> NPN 베이스, 부저 +는 3V3, 부저 -는 NPN 컬렉터");
    if (need(&buz_fd, BUZZER_DEV, O_WRONLY, "부저") < 0)
        return;

    step("잘못된 입력 거절 (1바이트, 값 0과 1만)");
    r = write(buz_fd, &v, 1);
    e = errno;
    expect_err("부저 값 2", r, e, EINVAL);
    r = write(buz_fd, two, sizeof(two));
    e = errno;
    expect_err("부저 2바이트", r, e, EINVAL);

    step("0.5초 울리기 (도착 알림과 같은 길이)");
    beep(500);
    ask("부저 0.5초", "삐 소리 한 번 (0.5초) 후 조용함",
        "소리가 없으면 NPN 다리 순서 (E, B, C는 모델마다 다름), 베이스 1kΩ, 부저 +가 3V3인지. "
        "안 멈추면 컬렉터와 이미터가 바뀌었는지");

    step("짧게 3번");
    for (i = 0; i < 3; i++) {
        beep(120);
        sleep_ms(180);
    }
    ask("부저 3번", "삑 삑 삑 세 번", "한 번만 울리고 계속되면 부저가 GPIO가 아니라 GND에 바로 연결됐는지");
}

/* ------------------------------------------------------------ 버튼 */

/* 1 = 이벤트 받음, 0 = 없음, -1 = 오류 (O_NONBLOCK으로 열었다는 전제) */
static int btn_read(unsigned char *ev)
{
    ssize_t r = read(btn_fd, ev, 1);

    if (r == 1)
        return 1;
    if (r < 0 && errno == EAGAIN)
        return 0;
    return -1;
}

/* 버튼 드라이버에 poll이 없어서 10ms마다 읽어 봄 */
static int btn_wait(int ms, unsigned char *ev)
{
    int waited, r;

    for (waited = 0; waited <= ms; waited += 10) {
        r = btn_read(ev);
        if (r != 0)
            return r;
        sleep_ms(10);
    }
    return 0;
}

static int btn_drain(void)
{
    unsigned char ev;
    int n = 0;

    while (btn_read(&ev) == 1)
        n++;
    return n;
}

/* 1 = 가상 입력(test_mode=1), 0 = 실제 입력, -1 = 모듈 없음 */
static int btn_test_mode(void)
{
    FILE *f = fopen(BUTTON_PARAM, "r");
    int c;

    if (!f)
        return -1;
    c = fgetc(f);
    fclose(f);
    return c == 'Y' || c == 'y' || c == '1';
}

static const char *btn_name(unsigned char ev)
{
    return ev >= 1 && ev <= 6 ? BTN[ev].name : "?";
}

static void test_button(void)
{
    unsigned char ev, got, extra;
    char name[80];
    int mode, i, n, r_, bounce, e;
    ssize_t r;

    section("버튼: /dev/button, IN 1층 GPIO5, 2층 GPIO6, 열림 GPIO12, 닫힘 GPIO16, OUT1 ▲ GPIO13, OUT2 ▼ GPIO26");
    mode = btn_test_mode();
    if (need(&btn_fd, BUTTON_DEV, O_RDWR | O_NONBLOCK, "버튼") < 0)
        return;
    if (mode < 0) {
        record("버튼 모드", FAIL, "%s 없음 (button 모듈 적재 확인)", BUTTON_PARAM);
        return;
    }
    printf("   모드: %s\n", mode ? "가상 입력 (test_mode=1, GPIO와 인터럽트를 쓰지 않음)"
                               : "실제 입력 (test_mode=0, GPIO 인터럽트)");
    n = btn_drain();
    if (n)
        printf("   (시작 전에 쌓여 있던 이벤트 %d개 버림)\n", n);

    step("빈 FIFO 읽기 (O_NONBLOCK이면 EAGAIN)");
    r = read(btn_fd, &ev, 1);
    e = errno;
    expect_err("버튼 빈 FIFO", r, e, EAGAIN);

    if (mode) {
        step("가상 이벤트 1~6: write로 넣고 read로 같은 번호가 나오는지");
        ev = 0;
        r = write(btn_fd, &ev, 1);
        e = errno;
        expect_err("버튼 가상 값 0", r, e, EINVAL);
        for (i = 1; i <= 6; i++) {
            snprintf(name, sizeof(name), "버튼 가상 %d (%s)", i, BTN[i].name);
            ev = (unsigned char)i;
            if (write(btn_fd, &ev, 1) != 1) {
                record(name, FAIL, "write: %s", strerror(errno));
                continue;
            }
            got = 0;
            if (btn_read(&got) != 1)
                record(name, FAIL, "%s", "read에 이벤트가 없음");
            else if (got != ev)
                record(name, FAIL, "넣은 %d, 나온 %d", i, got);
            else
                ok(name);
        }
        record("실제 버튼 6개", SKIP, "%s", "가상 모드라 GPIO 입력은 확인 안 함 (test_mode=0으로 적재해야 확인)");
        return;
    }

    step("실제 입력 모드에서는 write 금지 (EPERM)");
    ev = 1;
    r = write(btn_fd, &ev, 1);
    e = errno;
    expect_err("버튼 write 금지", r, e, EPERM);

    if (auto_mode) {
        record("실제 버튼 6개", SKIP, "%s", "자동 모드라 누르기 확인 안 함 (--auto 없이 실행)");
        return;
    }

    step("버튼 6개를 하나씩 누르기 (각 10초 안에, 누르면 바로 다음으로)");
    for (i = 1; i <= 6; i++) {
        snprintf(name, sizeof(name), "버튼 %d %s", i, BTN[i].name);
        btn_drain();
        printf("   [%d/6] %s 버튼 (GPIO%d, 헤더 %d번)을 눌렀다 떼세요 > ",
               i, BTN[i].name, BTN[i].gpio, BTN[i].pin);
        fflush(stdout);
        r_ = btn_wait(BTN_WAIT_MS, &ev);
        printf("\n");
        if (r_ < 0) {
            record(name, FAIL, "read: %s", strerror(errno));
            continue;
        }
        if (r_ == 0) {
            record(name, FAIL, "%s",
                   "10초 동안 입력 없음: 버튼 다리 방향 (대각선 두 다리), 흰색 GPIO 선, GND 선");
            continue;
        }
        bounce = 0;
        while (btn_wait(BTN_BOUNCE_MS, &extra) == 1)
            bounce++;
        if (ev != i)
            record(name, FAIL, "다른 번호 %d (%s)가 들어옴: 흰색 선이 GPIO%d 줄이 아닌 다른 줄에",
                   ev, btn_name(ev), BTN[i].gpio);
        else if (bounce)
            record(name, PASS, "떨림으로 이벤트 %d개 더 들어옴 (디바운스 없음, 앱에서 무시해야 함)", bounce);
        else
            ok(name);
    }
}

/* ------------------------------------------------------------ 시나리오 */

static void door(int opening)
{
    uint8_t frame[8];
    int i, k, row;

    for (i = 0; i < 4; i++) {
        k = opening ? i : 3 - i;
        frame[0] = 0xFF;
        for (row = 1; row < 8; row++)
            frame[row] = DOOR_PANEL[k];
        if (dot_show(frame) < 0)
            return;
        sleep_ms(250);
    }
}

static void scroll_up(int ms_total)
{
    uint8_t frame[8];
    int s, row;

    for (s = 0; s * 120 < ms_total; s++) {
        for (row = 0; row < 8; row++)
            frame[row] = PIC_UP[(row + s) % 8];
        if (dot_show(frame) < 0)
            return;
        sleep_ms(120);
    }
}

/* 2층 호출(이벤트 2 또는 6)을 기다림. 다른 버튼은 무시 */
static int wait_call(int ms, unsigned char *ev)
{
    int waited, r;

    for (waited = 0; waited <= ms; waited += 10) {
        r = btn_read(ev);
        if (r < 0)
            return -1;
        if (r == 1 && (*ev == 2 || *ev == 6))
            return 1;
        if (r == 1)
            printf("   (호출이 아닌 %s 버튼, 무시)\n", btn_name(*ev));
        sleep_ms(10);
    }
    return 0;
}

static void test_scenario(void)
{
    unsigned char ev = 0;
    int mode, r;

    section("시나리오: 1층에 있는 엘리베이터를 2층에서 부름 -> 올라감 -> 도착 (드라이버 4개 함께)");
    if (need(&sseg_fd, SSEG_DEV, O_WRONLY, "7세그") < 0 ||
        need(&dot_fd, ELEV_DOT_DEV, O_WRONLY, "도트") < 0 ||
        need(&buz_fd, BUZZER_DEV, O_WRONLY, "부저") < 0) {
        record("시나리오", SKIP, "%s", "출력 장치를 못 열어서 건너뜀");
        return;
    }
    mode = btn_test_mode();
    if (mode >= 0)
        need(&btn_fd, BUTTON_DEV, O_RDWR | O_NONBLOCK, "버튼");

    step("시작: 7세그 세 곳 1, 도트 꺼짐");
    if (sseg_chain(1, 1, 1) < 0 || dot_cmd(ELEV_DOT_CLEAR) < 0)
        return;

    if (btn_fd < 0) {
        printf("   버튼 장치가 없어서 부르기 없이 진행\n");
    } else if (mode == 1) {
        step("가상 호출: OUT2 ▼ 호출 이벤트 6을 write로 넣고 read로 받음");
        btn_drain();
        ev = 6;
        if (write(btn_fd, &ev, 1) == 1 && btn_read(&ev) == 1)
            printf("   받은 이벤트 %d (%s)\n", ev, btn_name(ev));
        else
            record("시나리오 가상 호출", FAIL, "%s", strerror(errno));
    } else if (auto_mode) {
        printf("   자동 모드라 버튼을 기다리지 않고 진행\n");
    } else {
        step("2층에서 부르기: OUT2 ▼ 호출 버튼이나 안쪽 2층 버튼을 누르세요 (20초)");
        btn_drain();
        r = wait_call(CALL_WAIT_MS, &ev);
        if (r == 1)
            printf("   받은 이벤트 %d (%s)\n", ev, btn_name(ev));
        else
            record("시나리오 호출", SKIP, "%s", "20초 동안 호출이 없어서 버튼 없이 진행");
    }

    step("이동: 세 곳 도트에 ▲가 위로 흐름 (2초), 7세그는 아직 1");
    scroll_up(2000);

    step("도착: 7세그 세 곳 2, 부저 0.5초, 문 열림 -> 1초 -> 닫힘");
    if (sseg_chain(2, 2, 2) < 0)
        return;
    beep(500);
    door(1);
    sleep_ms(1000);
    door(0);
    dot_cmd(ELEV_DOT_CLEAR);
    ask("시나리오", "▲가 위로 흐름 -> 숫자가 세 곳 모두 2 + 삐 0.5초 -> 문이 열렸다 닫힘",
        "앞 단계에서 FAIL이 난 부품부터 확인");
}

/* ------------------------------------------------------------ main */

static void cleanup(void)
{
    uint8_t off = 0;

    if (buz_fd >= 0) {
        if (write(buz_fd, &off, 1) < 0)
            perror("buzzer off");
        close(buz_fd);
    }
    if (dot_fd >= 0) {
        ioctl(dot_fd, ELEV_DOT_CLEAR);
        close(dot_fd);
    }
    if (sseg_fd >= 0)
        close(sseg_fd);
    if (btn_fd >= 0)
        close(btn_fd);
}

/* Ctrl+C: 부저와 도트를 끄고 끝냄 */
static void on_signal(int sig)
{
    uint8_t off = 0;

    if (buz_fd >= 0 && write(buz_fd, &off, 1) < 0)
        off = 1;
    if (dot_fd >= 0)
        ioctl(dot_fd, ELEV_DOT_CLEAR);
    _exit(128 + sig);
}

static int summary(void)
{
    int i, count[4] = { 0 };

    printf("\n==== 결과\n");
    for (i = 0; i < nresults; i++) {
        count[results[i].kind]++;
        printf("  %s  %s%s%s\n", KIND[results[i].kind], results[i].name,
               results[i].note[0] ? ": " : "", results[i].note);
    }
    printf("\n  PASS %d, FAIL %d, SKIP %d, LOOK %d\n", count[PASS], count[FAIL], count[SKIP], count[LOOK]);
    if (count[LOOK])
        printf("  LOOK = 자동 모드라 눈이나 귀로 확인하지 않은 항목\n");
    return count[FAIL] ? 1 : 0;
}

static void usage(const char *prog)
{
    fprintf(stderr, "사용법: sudo %s [all|7seg|dot|buzzer|button|scenario] [--auto]\n", prog);
}

int main(int argc, char **argv)
{
    static const char *const items[] = { "all", "7seg", "dot", "buzzer", "button", "scenario" };
    const char *what = NULL;
    int i, known = 0, all;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--auto")) {
            auto_mode = 1;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else if (!what && argv[i][0] != '-') {
            what = argv[i];
        } else {
            usage(argv[0]);
            return 2;
        }
    }
    if (!what)
        what = "all";
    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); i++)
        if (!strcmp(what, items[i]))
            known = 1;
    if (!known) {
        usage(argv[0]);
        return 2;
    }
    if (!isatty(STDIN_FILENO))
        auto_mode = 1;

    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    printf("2층 엘리베이터 전체 테스트: %s, %s\n", what,
           auto_mode ? "자동 (질문 없음)" : "눈과 귀로 확인하며 Enter 또는 n");

    all = !strcmp(what, "all");
    if (all || !strcmp(what, "7seg"))
        test_sseg();
    if (all || !strcmp(what, "dot"))
        test_dot();
    if (all || !strcmp(what, "buzzer"))
        test_buzzer();
    if (all || !strcmp(what, "button"))
        test_button();
    if (all || !strcmp(what, "scenario"))
        test_scenario();

    cleanup();
    return summary();
}
