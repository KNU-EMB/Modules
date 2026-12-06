/*
 * dottest.c - elev_dot 드라이버 단독 시연 (2차 면담)
 * 실행: sudo ./dottest <명령>   (명령 목록은 인자 없이 실행하면 나옴)
 * 한 바이트 = 한 행 (위 -> 아래), bit7 = 왼쪽 점
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>

#include "elev_dot.h"

#define FRAME_MS  120   /* 스크롤 한 칸 시간 */

static const uint8_t PIC_UP[8] = {
    0x18,   /* ...##... */
    0x3C,   /* ..####.. */
    0x7E,   /* .######. */
    0xDB,   /* ##.##.## */
    0x18,   /* ...##... */
    0x18,   /* ...##... */
    0x18,   /* ...##... */
    0x00,   /* ........ */
};

static const uint8_t PIC_DOWN[8] = {
    0x00, 0x18, 0x18, 0x18, 0xDB, 0x7E, 0x3C, 0x18,
};

/* 문: 맨 윗줄은 문틀, 아래 7줄은 양쪽 문짝 (닫힘 -> 열림 순서) */
static const uint8_t DOOR_PANEL[4] = {
    0xFF,   /* ######## 닫힘 */
    0xE7,   /* ###..### */
    0xC3,   /* ##....## */
    0x81,   /* #......# 열림 */
};

static int fd;

static void msleep_(int ms)
{
    usleep(ms * 1000);
}

static int show(const uint8_t pic[8])
{
    if (write(fd, pic, ELEV_DOT_ROWS) != ELEV_DOT_ROWS) {
        perror("write " ELEV_DOT_DEV);
        return -1;
    }
    return 0;
}

static void door_frame(int k, uint8_t frame[8])
{
    int r;

    frame[0] = 0xFF;
    for (r = 1; r < 8; r++)
        frame[r] = DOOR_PANEL[k];
}

/* 화살표를 위(up=1) 또는 아래(up=0)로 흘려보냄 */
static void scroll(const uint8_t pic[8], int up, int ms_total)
{
    uint8_t frame[8];
    int step, r;

    for (step = 0; step * FRAME_MS < ms_total; step++) {
        for (r = 0; r < 8; r++)
            frame[r] = up ? pic[(r + step) % 8] : pic[(r + 8 - step % 8) % 8];
        if (show(frame) < 0)
            return;
        msleep_(FRAME_MS);
    }
}

/* opening=1: 닫힘 -> 열림, opening=0: 열림 -> 닫힘 */
static void door(int opening)
{
    uint8_t frame[8];
    int i;

    for (i = 0; i < 4; i++) {
        door_frame(opening ? i : 3 - i, frame);
        if (show(frame) < 0)
            return;
        msleep_(250);
    }
}

/* 점 하나씩 R1C1 -> R1C8 -> ... -> R8C8. 왼쪽 위에서 오른쪽으로 가면 핀맵과 방향이 맞음 */
static void scan(void)
{
    uint8_t frame[8];
    int r, c;

    for (r = 0; r < 8; r++) {
        for (c = 0; c < 8; c++) {
            memset(frame, 0, sizeof(frame));
            frame[r] = 0x80 >> c;
            if (show(frame) < 0)
                return;
            printf("R%d C%d\n", r + 1, c + 1);
            fflush(stdout);
            msleep_(150);
        }
    }
    ioctl(fd, ELEV_DOT_CLEAR, NULL);
}

/* 매트릭스 3개에 다른 그림 (IN ▲, OUT1 문 열림, OUT2 ▼). 24바이트 write, nmat=3일 때만 성공 */
static void multi(void)
{
    uint8_t buf[ELEV_DOT_MAX * ELEV_DOT_ROWS];

    memcpy(buf, PIC_UP, 8);
    door_frame(3, buf + 8);
    memcpy(buf + 16, PIC_DOWN, 8);
    if (write(fd, buf, sizeof(buf)) != (ssize_t)sizeof(buf))
        perror("write 24 bytes (nmat=3 필요)");
}

static void print_usage(const char *prog)
{
    printf("usage: %s <command> [sec]\n", prog);
    printf("  up | down               화살표 한 장\n");
    printf("  scrollup | scrolldown   화살표 스크롤 (기본 5초, [sec]로 변경)\n");
    printf("  open | close            문 열림 / 닫힘 애니메이션\n");
    printf("  scan                    점 하나씩 켜기 (핀맵 확인)\n");
    printf("  all | clear             ioctl 전체 켜기 / 끄기\n");
    printf("  multi                   매트릭스 3개에 다른 그림 (nmat=3)\n");
    printf("  demo                    상승 -> 도착 문 열림 -> 닫힘 -> 하강 -> 끄기\n");
}

int main(int argc, char **argv)
{
    const char *cmd;
    int ms;

    if (argc < 2 || argc > 3) {
        print_usage(argv[0]);
        return 1;
    }
    cmd = argv[1];
    ms = (argc == 3) ? atoi(argv[2]) * 1000 : 5000;
    if (ms <= 0) {
        print_usage(argv[0]);
        return 1;
    }

    fd = open(ELEV_DOT_DEV, O_WRONLY);
    if (fd < 0) {
        perror("open " ELEV_DOT_DEV);
        return 1;
    }

    if (!strcmp(cmd, "up")) {
        show(PIC_UP);
    } else if (!strcmp(cmd, "down")) {
        show(PIC_DOWN);
    } else if (!strcmp(cmd, "scrollup")) {
        scroll(PIC_UP, 1, ms);
    } else if (!strcmp(cmd, "scrolldown")) {
        scroll(PIC_DOWN, 0, ms);
    } else if (!strcmp(cmd, "open")) {
        door(1);
    } else if (!strcmp(cmd, "close")) {
        door(0);
    } else if (!strcmp(cmd, "scan")) {
        scan();
    } else if (!strcmp(cmd, "all")) {
        ioctl(fd, ELEV_DOT_FILL, NULL);
    } else if (!strcmp(cmd, "clear")) {
        ioctl(fd, ELEV_DOT_CLEAR, NULL);
    } else if (!strcmp(cmd, "multi")) {
        multi();
    } else if (!strcmp(cmd, "demo")) {
        printf("상승\n");
        scroll(PIC_UP, 1, 4000);
        printf("도착, 문 열림\n");
        door(1);
        msleep_(2000);
        printf("문 닫힘\n");
        door(0);
        printf("하강\n");
        scroll(PIC_DOWN, 0, 4000);
        ioctl(fd, ELEV_DOT_CLEAR, NULL);
    } else {
        print_usage(argv[0]);
        close(fd);
        return 1;
    }

    close(fd);   /* 닫아도 그림은 드라이버가 계속 그림 */
    return 0;
}
