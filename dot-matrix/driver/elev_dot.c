/*
 * elev_dot.c - 엘리베이터 8x8 도트매트릭스 드라이버 (임베디드시스템 기말 프로젝트, 임창학)
 *
 * 부품: 788BS 8x8 도트매트릭스 + 74HC595 (매트릭스마다 행 칩 1 + 열 칩 1)
 * 핀: DS = GPIO23, SH_CP = GPIO24, ST_CP = GPIO25 (Raspberry Pi 4B, 레지스터 직접 제어)
 * 체인: GPIO23 -> U4(IN 행) -> U5(IN 열) -> U6(OUT1 행) -> U7(OUT1 열) -> U8(OUT2 행) -> U9(OUT2 열)
 * 연결: 행 칩 Q0~Q7 -> R1~R8 (직결), 열 칩 Q0~Q7 -> 1kΩ -> C1~C8
 * 788BS: 행 = 애노드(+), 열 = 캐소드(-) -> 행 칩 HIGH 이고 열 칩 LOW 인 점만 켜짐
 *
 * 동작: 한 번에 한 행만 켜고 hrtimer로 1ms마다 다음 행으로 넘어감 (8ms에 한 화면, 잔상 효과)
 *       write()는 화면 버퍼만 바꾸고, 실제로 그리는 일은 타이머가 계속 함
 *   write 8바이트       = 모든 매트릭스에 같은 그림
 *   write nmat*8바이트  = [IN, OUT1, OUT2] 순서로 각각 다른 그림
 *   한 바이트 = 한 행 (위 -> 아래), bit7 = 왼쪽 점(C1) ... bit0 = 오른쪽 점(C8)
 *   ioctl ELEV_DOT_CLEAR = 전부 끄기, ELEV_DOT_FILL = 전부 켜기
 * 모듈 인자: nmat = 체인에 달린 매트릭스 수 (1~3, 기본 3)
 *   체인 끝 쪽 칩이 없어도 마지막에 보낸 16비트가 U4·U5에 남으므로 매트릭스 1개도 기본값으로 동작
 */
#include <linux/atomic.h>
#include <linux/bitrev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/printk.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#include <asm/io.h>

#include "elev_dot.h"

#define SUCCESS      0
#define DEVICE_NAME  "elev_dot"

#define GPIO_BASE_ADDR  0xFE200000 /* For RPI 4B */

#define PIN_DS  23  /* 보낼 비트 */
#define PIN_SH  24  /* SH_CP: 올라갈 때 DS 한 비트를 밀어 넣음 */
#define PIN_ST  25  /* ST_CP: 올라갈 때 밀어 넣은 값이 출력 핀에 나감 */

#define ROW_PERIOD_NS  (1000 * 1000)   /* 한 행을 켜 두는 시간 1ms */

/* 788BS 극성: 행 칩은 고른 행만 HIGH, 열 칩은 켤 점만 LOW */
#define ROW_BYTE(r)  ((uint8_t)(1 << (r)))        /* 행 r -> 행 칩 Q(r) -> R(r+1) */
#define COL_BYTE(p)  ((uint8_t)~bitrev8(p))       /* 그림 bit7(왼쪽) -> 열 칩 Q0(C1), 켤 점은 0 */
#define ROW_OFF  0x00
#define COL_OFF  0xFF

enum {
    CDEV_NOT_USED = 0,
    CDEV_EXCLUSIVE_OPEN = 1,
};

static atomic_t already_open = ATOMIC_INIT(CDEV_NOT_USED);
static int major;
static struct class *cls;

static int nmat = ELEV_DOT_MAX;
module_param(nmat, int, 0444);
MODULE_PARM_DESC(nmat, "number of 8x8 matrices on the chain (1-3)");

/* Covers GPIO pin 23, 24, 25 */
static volatile uint32_t *gpfsel2;
static volatile uint32_t *gpset0;
static volatile uint32_t *gpclr0;

static uint8_t fb[ELEV_DOT_MAX][ELEV_DOT_ROWS];   /* 화면 버퍼: write가 쓰고 타이머가 읽음 */
static DEFINE_SPINLOCK(fb_lock);
static int cur_row;                               /* 다음에 그릴 행 (타이머만 씀) */
static struct hrtimer dot_timer;

/* 1바이트를 MSB부터 밀어 넣음: 8번 밀고 나면 bit7 -> Q7, bit0 -> Q0 */
static void dot_shift_byte(uint8_t val)
{
    int i;

    for (i = 7; i >= 0; i--) {
        if (val & (1 << i))
            *gpset0 = 1 << PIN_DS;
        else
            *gpclr0 = 1 << PIN_DS;

        *gpset0 = 1 << PIN_SH;   /* SH_CP 올라감 -> DS 값이 한 칸 밀려 들어감 */
        ndelay(100);
        *gpclr0 = 1 << PIN_SH;
        ndelay(100);
    }
}

/* ST_CP 펄스: 지금까지 밀어 넣은 값이 모든 칩의 출력 핀에 한꺼번에 나감 */
static void dot_latch(void)
{
    *gpset0 = 1 << PIN_ST;
    ndelay(100);
    *gpclr0 = 1 << PIN_ST;
}

/* 행 r 하나를 모든 매트릭스에 동시에 그림. 먼저 보낸 바이트가 체인 끝 칩으로 가므로 끝(OUT2 열)부터 보냄 */
static void dot_show_row(int r)
{
    uint8_t line[ELEV_DOT_MAX];
    unsigned long flags;
    int m;

    spin_lock_irqsave(&fb_lock, flags);
    for (m = 0; m < nmat; m++)
        line[m] = fb[m][r];
    spin_unlock_irqrestore(&fb_lock, flags);

    for (m = nmat - 1; m >= 0; m--) {
        dot_shift_byte(COL_BYTE(line[m]));   /* 열 칩 (체인에서 행 칩 다음) */
        dot_shift_byte(ROW_BYTE(r));          /* 행 칩 */
    }
    dot_latch();   /* 행과 열이 같은 순간에 바뀌어서 이전 행 그림이 새 행에 번지지 않음 */
}

/* 모든 행 끄기 (행 칩 전부 LOW, 열 칩 전부 HIGH) */
static void dot_blank(void)
{
    int m;

    for (m = nmat - 1; m >= 0; m--) {
        dot_shift_byte(COL_OFF);
        dot_shift_byte(ROW_OFF);
    }
    dot_latch();
}

/* 1ms마다 커널이 부르는 함수: 한 행 그리고, 다음 호출 예약 */
static enum hrtimer_restart dot_tick(struct hrtimer *t)
{
    dot_show_row(cur_row);
    cur_row = (cur_row + 1) % ELEV_DOT_ROWS;

    hrtimer_forward_now(t, ns_to_ktime(ROW_PERIOD_NS));
    return HRTIMER_RESTART;
}

static int dot_open(struct inode *inode, struct file *file)
{
    if (atomic_cmpxchg(&already_open, CDEV_NOT_USED, CDEV_EXCLUSIVE_OPEN))
        return -EBUSY;

    try_module_get(THIS_MODULE);

    return SUCCESS;
}

static int dot_release(struct inode *inode, struct file *file)
{
    atomic_set(&already_open, CDEV_NOT_USED);
    module_put(THIS_MODULE);

    return SUCCESS;
}

static ssize_t dot_write(struct file *filp, const char __user *buff,
                         size_t len, loff_t *off)
{
    uint8_t buf[ELEV_DOT_MAX * ELEV_DOT_ROWS];
    unsigned long flags;
    int m;

    if (len != ELEV_DOT_ROWS && len != (size_t)nmat * ELEV_DOT_ROWS)
        return -EINVAL;

    if (copy_from_user(buf, buff, len))   /* 잠들 수 있는 일은 잠금 밖에서 */
        return -EFAULT;

    spin_lock_irqsave(&fb_lock, flags);   /* 타이머(인터럽트)가 반쯤 바뀐 버퍼를 읽지 않게 */
    for (m = 0; m < nmat; m++)
        memcpy(fb[m], len == ELEV_DOT_ROWS ? buf : buf + m * ELEV_DOT_ROWS, ELEV_DOT_ROWS);
    spin_unlock_irqrestore(&fb_lock, flags);

    return len;
}

static long dot_ioctl(struct file *filp, unsigned int cmd, unsigned long data)
{
    unsigned long flags;
    uint8_t v;

    switch (cmd) {
    case ELEV_DOT_CLEAR:
        v = 0x00;
        break;
    case ELEV_DOT_FILL:
        v = 0xFF;
        break;
    default:
        return -ENOTTY;   /* 모르는 명령은 아무것도 바꾸지 않음 */
    }

    spin_lock_irqsave(&fb_lock, flags);
    memset(fb, v, sizeof(fb));
    spin_unlock_irqrestore(&fb_lock, flags);

    return SUCCESS;
}

static struct file_operations chardev_fops = {
    .owner = THIS_MODULE,
    .write = dot_write,
    .unlocked_ioctl = dot_ioctl,
    .open = dot_open,
    .release = dot_release,
};

static void dot_unmap(void)
{
    if (gpfsel2)
        iounmap(gpfsel2);
    if (gpset0)
        iounmap(gpset0);
    if (gpclr0)
        iounmap(gpclr0);
}

static int __init dot_init(void)
{
    if (nmat < 1 || nmat > ELEV_DOT_MAX) {
        pr_alert("elev_dot: nmat must be 1-%d (got %d)\n", ELEV_DOT_MAX, nmat);
        return -EINVAL;
    }

    /* gpio code */
    gpfsel2 = (uint32_t *)ioremap(GPIO_BASE_ADDR + 0x08, 4);
    gpset0 = (uint32_t *)ioremap(GPIO_BASE_ADDR + 0x1C, 4);
    gpclr0 = (uint32_t *)ioremap(GPIO_BASE_ADDR + 0x28, 4);
    if (!gpfsel2 || !gpset0 || !gpclr0) {
        dot_unmap();
        return -ENOMEM;
    }

    /* FSEL23,24,25 -> OUTPUT(001). 읽고 바꾸고 다시 써서 같은 레지스터의 다른 핀(GPIO27 등)은 그대로 */
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 9)) | (1 << 9);     /* GPIO23: bit 9~11 */
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 12)) | (1 << 12);   /* GPIO24: bit 12~14 */
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 15)) | (1 << 15);   /* GPIO25: bit 15~17 */
    *gpclr0 = (1 << PIN_DS) | (1 << PIN_SH) | (1 << PIN_ST);
    dot_blank();

    /* device file creation code (template) */
    major = register_chrdev(0, DEVICE_NAME, &chardev_fops);
    if (major < 0) {
        pr_alert("Registering char device failed with %d\n", major);
        dot_unmap();
        return major;
    }
    pr_info("I was assigned major number %d.\n", major);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    cls = class_create(DEVICE_NAME);
#else
    cls = class_create(THIS_MODULE, DEVICE_NAME);
#endif
    if (IS_ERR(cls)) {
        unregister_chrdev(major, DEVICE_NAME);
        dot_unmap();
        return PTR_ERR(cls);
    }
    device_create(cls, NULL, MKDEV(major, 0), NULL, DEVICE_NAME);
    pr_info("Device created on /dev/%s (nmat=%d)\n", DEVICE_NAME, nmat);

    /* 행 스캔 시작: 1ms 뒤 첫 호출 */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
    hrtimer_setup(&dot_timer, dot_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
#else
    hrtimer_init(&dot_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    dot_timer.function = dot_tick;
#endif
    hrtimer_start(&dot_timer, ns_to_ktime(ROW_PERIOD_NS), HRTIMER_MODE_REL);

    return SUCCESS;
}

static void __exit dot_exit(void)
{
    hrtimer_cancel(&dot_timer);   /* 타이머가 완전히 멈춘 뒤에 */
    dot_blank();                  /* 화면을 끄고 */

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);

    dot_unmap();                  /* 마지막에 레지스터 매핑 해제 */
    pr_info("elev_dot: removed\n");
}

module_init(dot_init);
module_exit(dot_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("8x8 dot matrix (788BS) via 74HC595 chain, row scan by hrtimer");
