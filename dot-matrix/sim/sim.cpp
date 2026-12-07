// elev_dot 드라이버의 하드웨어 부분을 PC에서 검증하는 시뮬레이터
// - elev_dot.c에서 함수(dot_shift_byte, dot_show_row, dot_blank, dot_write, dot_ioctl)를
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
static double simclock_us;           // udelay가 흘려보낸 가상 시간 (고스트 측정용)
#define udelay(x) (simclock_us += (x))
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
static void on_latch();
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
        on_latch();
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

// 래치마다 IN 매트릭스 상태를 기록 (비트마다 래치하면 밀리는 도중의 상태가 잠깐씩 출력되어 고스트가 됨)
static int rec_on;
static int rec_n;
static double rec_t[4096];
static unsigned char rec_lit[4096][8][8];
static void on_latch()
{
    if (!rec_on || rec_n >= 4096)
        return;
    rec_t[rec_n] = simclock_us;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++)
            rec_lit[rec_n][r][c] = q[r] == 1 && q[8 + c] == 0;
    rec_n++;
}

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
    CHECK(dot_write(nullptr, (const char *)a, 8, nullptr) == 8, "write 8");
    for (int m = 0; m < 3; m++)
        CHECK(!memcmp(fb[m], a, 8), "write 8 -> matrix %d copy", m);
    CHECK(dot_write(nullptr, (const char *)a, 24, nullptr) == 24, "write 24");
    for (int m = 0; m < 3; m++)
        CHECK(!memcmp(fb[m], a + 8 * m, 8), "write 24 -> matrix %d", m);
    CHECK(dot_write(nullptr, (const char *)a, 16, nullptr) == -EINVAL, "write 16 must be -EINVAL");
    CHECK(dot_write(nullptr, (const char *)a, 0, nullptr) == -EINVAL, "write 0 must be -EINVAL");
    CHECK(dot_ioctl(nullptr, ELEV_DOT_FILL, 0) == 0, "ioctl FILL");
    for (int m = 0; m < 3; m++)
        for (int r = 0; r < 8; r++)
            CHECK(fb[m][r] == 0xFF, "FILL fb");
    CHECK(dot_ioctl(nullptr, ELEV_DOT_CLEAR, 0) == 0, "ioctl CLEAR");
    for (int m = 0; m < 3; m++)
        for (int r = 0; r < 8; r++)
            CHECK(fb[m][r] == 0x00, "CLEAR fb");
    memset(fb, 0x5A, sizeof(fb));
    CHECK(dot_ioctl(nullptr, 0x1234, 0) == 0, "unknown ioctl returns SUCCESS (class 7segment style)");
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

// ▲를 16 tick(2화면) 그리면서 래치 기록 → 두 번째 화면 8ms 동안 점마다 켜진 시간
static void ghost_report()
{
    static const uint8_t up[8] = {0x18, 0x3C, 0x7E, 0xDB, 0x18, 0x18, 0x18, 0x00};
    for (int m = 0; m < 3; m++)
        memcpy(fb[m], up, 8);
    rec_on = 1;
    rec_n = 0;
    for (int k = 0; k < 16; k++) {
        simclock_us = k * 1000.0;
        dot_show_row(k % 8);
    }
    rec_on = 0;
    double on[8][8] = {};
    for (int i = 0; i < rec_n; i++) {
        double a = rec_t[i], b = i + 1 < rec_n ? rec_t[i + 1] : 16000.0;
        if (b <= 8000.0)
            continue;
        if (a < 8000.0)
            a = 8000.0;
        for (int r = 0; r < 8; r++)
            for (int c = 0; c < 8; c++)
                if (rec_lit[i][r][c])
                    on[r][c] += b - a;
    }
    double real_min = 1e9, ghost_max = 0;
    int ghosts = 0;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            int want = up[r] & (0x80 >> c);
            if (want && on[r][c] < real_min)
                real_min = on[r][c];
            if (!want && on[r][c] > 0) {
                ghosts++;
                if (on[r][c] > ghost_max)
                    ghost_max = on[r][c];
            }
        }
    printf("고스트 검사: 한 화면(8ms) 동안 진짜 점은 최소 %.0fus 켜짐, 켜지면 안 되는 점 %d개 (최대 %.0fus, 진짜 점의 %.1f%%)\n",
           real_min, ghosts, ghost_max, real_min > 0 ? 100.0 * ghost_max / real_min : 0.0);
    CHECK(ghosts == 0, "ghost: %d dots that must stay dark were lit while shifting", ghosts);
}

int main()
{
    for (unsigned s = 1; s <= 150; s++)
        test_scan(3, s * 7);
    test_blank();
    test_write_ioctl();
    nmat = 3;
    long w0 = nwrites;
    double t0 = simclock_us;
    dot_show_row(0);
    printf("tick 1번 레지스터 쓰기 %ld번, udelay(1) 합계 %.0fus (1ms 중)\n", nwrites - w0, simclock_us - t0);
    show_up_arrow();
    ghost_report();
    printf(fails ? "RESULT: %d FAIL\n" : "RESULT: PASS (scan 3 matrices x 150 random frames, blank, write/ioctl)\n", fails);
    return fails ? 1 : 0;
}
