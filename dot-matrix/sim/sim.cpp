// elev_dot 드라이버의 하드웨어 부분을 PC에서 검증하는 시뮬레이터
// - elev_dot.c에서 함수(dot_shift_byte, dot_latch, dot_show_row, dot_blank, dot_write, dot_ioctl)를
//   그대로 잘라 와서(run_sim.sh) 컴파일한다. 코드를 다시 쓰지 않으므로 드라이버 그대로를 시험함
// - GPSET0/GPCLR0 쓰기를 가로채 핀 레벨을 만들고, 74HC595 6개 체인(SH_CP 상승 = 시프트, ST_CP 상승 = 래치)과
//   788BS(행 = 애노드, 열 = 캐소드; 행 칩 Q(k) -> R(k+1), 열 칩 Q(k) -> C(k+1))를 흉내 냄
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/types.h>

#include "elev_dot.h"

// ---- 커널 API 대역
#define SUCCESS 0
#define __user
typedef long long loff_t_;
#define loff_t loff_t_
struct file;
#define ndelay(x) ((void)0)
#define spin_lock_irqsave(l, f) ((void)(f = 0))
#define spin_unlock_irqrestore(l, f) ((void)(f))
#define copy_from_user(d, s, n) (memcpy((d), (s), (n)), 0)
static uint8_t bitrev8(uint8_t v)
{
    uint8_t r = 0;
    for (int i = 0; i < 8; i++)
        if (v & (1 << i))
            r |= 1 << (7 - i);
    return r;
}
static int fb_lock;
static int nmat;
static uint8_t fb[ELEV_DOT_MAX][ELEV_DOT_ROWS];

// ---- 핀 + 74HC595 체인 모델
static int lvl[32];
static int sr[48], q[48];   // sr = 시프트 레지스터, q = 출력 핀(래치). 칩 c의 Qj = 인덱스 c*8 + j
static long nwrites;
static void pin_change(int pin, int v)
{
    int old = lvl[pin];
    lvl[pin] = v;
    if (old || !v)
        return;
    if (pin == 24) {                    // SH_CP 상승: Q0 <- DS, Qn <- Qn-1, 앞 칩 Q7 -> 다음 칩 Q0
        for (int i = 47; i > 0; i--)
            sr[i] = sr[i - 1];
        sr[0] = lvl[23];
    } else if (pin == 25) {             // ST_CP 상승: 시프트 레지스터 -> 출력 핀
        memcpy(q, sr, sizeof(sr));
    }
}
struct Reg {
    int set;
    Reg &operator=(uint32_t v)
    {
        nwrites++;
        for (int p = 0; p < 32; p++)
            if (v & (1u << p))
                pin_change(p, set);
        return *this;
    }
};
static Reg SETR{1}, CLRR{0};
static Reg *gpset0 = &SETR, *gpclr0 = &CLRR;

#include "extracted.inc"

// 788BS: 행 핀 HIGH 이고 열 핀 LOW 인 점만 켜짐. m = 매트릭스(0 IN, 1 OUT1, 2 OUT2)
static int lit(int m, int r, int c)
{
    return q[(2 * m) * 8 + r] == 1 && q[(2 * m + 1) * 8 + c] == 0;
}

static int fails;
#define CHECK(cond, ...) do { if (!(cond)) { fails++; if (fails <= 10) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static void test_scan(int n, unsigned seed)
{
    nmat = n;
    srand(seed);
    for (int m = 0; m < ELEV_DOT_MAX; m++)
        for (int r = 0; r < 8; r++)
            fb[m][r] = rand() & 0xFF;
    int seen[ELEV_DOT_MAX][8][8] = {};
    for (int r = 0; r < 8; r++) {
        dot_show_row(r);
        for (int m = 0; m < n; m++)
            for (int rr = 0; rr < 8; rr++)
                for (int c = 0; c < 8; c++) {
                    int want = (rr == r) && (fb[m][r] & (0x80 >> c));   // bit7 = 왼쪽 = C1
                    CHECK(lit(m, rr, c) == want, "nmat=%d tick row %d: matrix %d R%d C%d lit=%d want=%d",
                          n, r + 1, m, rr + 1, c + 1, lit(m, rr, c), want);
                    if (lit(m, rr, c))
                        seen[m][rr][c] = 1;
                }
        CHECK(lvl[24] == 0 && lvl[25] == 0, "SH/ST not back to LOW after tick (24=%d 25=%d)", lvl[24], lvl[25]);
    }
    for (int m = 0; m < n; m++)
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                CHECK(seen[m][r][c] == !!(fb[m][r] & (0x80 >> c)), "nmat=%d frame: matrix %d R%d C%d", n, m, r + 1, c + 1);
}

static void test_blank()
{
    nmat = 3;
    memset(fb, 0xFF, sizeof(fb));
    dot_show_row(3);
    dot_blank();
    for (int m = 0; m < 3; m++)
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                CHECK(!lit(m, r, c), "blank: matrix %d R%d C%d still lit", m, r + 1, c + 1);
}

static void test_write_ioctl()
{
    uint8_t a[24];
    for (int i = 0; i < 24; i++)
        a[i] = 0x11 * (i % 16) + i;
    nmat = 3;
    memset(fb, 0, sizeof(fb));
    CHECK(dot_write(nullptr, (const char *)a, 8, nullptr) == 8, "write 8 (nmat=3)");
    for (int m = 0; m < 3; m++)
        CHECK(!memcmp(fb[m], a, 8), "write 8 -> matrix %d copy", m);
    CHECK(dot_write(nullptr, (const char *)a, 24, nullptr) == 24, "write 24 (nmat=3)");
    for (int m = 0; m < 3; m++)
        CHECK(!memcmp(fb[m], a + 8 * m, 8), "write 24 -> matrix %d", m);
    CHECK(dot_write(nullptr, (const char *)a, 16, nullptr) == -EINVAL, "write 16 (nmat=3) must be -EINVAL");
    CHECK(dot_write(nullptr, (const char *)a, 0, nullptr) == -EINVAL, "write 0 must be -EINVAL");
    nmat = 1;
    CHECK(dot_write(nullptr, (const char *)a, 24, nullptr) == -EINVAL, "write 24 (nmat=1) must be -EINVAL");
    nmat = 3;
    CHECK(dot_ioctl(nullptr, ELEV_DOT_FILL, 0) == 0, "ioctl FILL");
    for (int m = 0; m < 3; m++)
        for (int r = 0; r < 8; r++)
            CHECK(fb[m][r] == 0xFF, "FILL fb");
    CHECK(dot_ioctl(nullptr, ELEV_DOT_CLEAR, 0) == 0, "ioctl CLEAR");
    for (int m = 0; m < 3; m++)
        for (int r = 0; r < 8; r++)
            CHECK(fb[m][r] == 0x00, "CLEAR fb");
    memset(fb, 0x5A, sizeof(fb));
    CHECK(dot_ioctl(nullptr, 0x1234, 0) == -ENOTTY, "unknown ioctl must be -ENOTTY");
    CHECK(fb[0][0] == 0x5A, "unknown ioctl must not touch fb");
}

static void show_up_arrow()
{
    static const uint8_t up[8] = {0x18, 0x3C, 0x7E, 0xDB, 0x18, 0x18, 0x18, 0x00};
    nmat = 1;
    memcpy(fb[0], up, 8);
    int seen[8][8] = {};
    for (int r = 0; r < 8; r++) {
        dot_show_row(r);
        for (int rr = 0; rr < 8; rr++)
            for (int c = 0; c < 8; c++)
                seen[rr][c] |= lit(0, rr, c);
    }
    printf("8 ticks (8ms) 동안 켜진 점, IN 매트릭스, 위 = R1, 왼쪽 = C1:\n");
    for (int r = 0; r < 8; r++) {
        printf("  ");
        for (int c = 0; c < 8; c++)
            putchar(seen[r][c] ? '#' : '.');
        putchar('\n');
    }
}

int main()
{
    for (int n = 1; n <= 3; n++)
        for (unsigned s = 1; s <= 50; s++)
            test_scan(n, s * 7 + n);
    test_blank();
    test_write_ioctl();
    nmat = 3;
    long w0 = nwrites;
    dot_show_row(0);
    printf("tick 1번(nmat=3) 레지스터 쓰기 %ld번, ndelay(100) %d번\n", nwrites - w0, 3 * 16 * 2 + 1);
    show_up_arrow();
    printf(fails ? "RESULT: %d FAIL\n" : "RESULT: PASS (scan nmat=1..3 x 50 random frames, blank, write/ioctl)\n", fails);
    return fails ? 1 : 0;
}
