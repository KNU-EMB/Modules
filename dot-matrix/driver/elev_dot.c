/*
 * elev_dot.c - 74HC595 + 8x8 dot matrix (788BS) driver (Embedded Systems, final project)
 * DS = GPIO23, SH_CP = GPIO24, ST_CP = GPIO25. Target: Raspberry Pi 4B.
 * 74HC595 x 6: row chip Q0~Q7 -> R1~R8, column chip Q0~Q7 -> C1~C8
 */
#include <linux/atomic.h>
#include <linux/bitrev.h>
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/kernel.h> /* for sprintf() */
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h> /* for get_user and put_user */
#include <linux/version.h>

#include <asm/io.h>
#include <asm/uaccess.h>

#include "elev_dot.h"

/*  Prototypes - this would normally go in a .h file */
static int dot_open(struct inode *, struct file *);
static int dot_release(struct inode *, struct file *);
static ssize_t dot_write(struct file *, const char __user *, size_t, loff_t *);
static ssize_t dot_ioctl(struct file *filp, unsigned int, unsigned long);

#define SUCCESS      0
#define DEVICE_NAME  "elev_dot"

enum {
    CDEV_NOT_USED = 0,
    CDEV_EXCLUSIVE_OPEN = 1,
};

/* Is device open? Used to prevent multiple access to device */
static atomic_t already_open = ATOMIC_INIT(CDEV_NOT_USED);

/* major number assigned to our device driver */
static int major;

static struct class *cls;

//#define GPIO_BASE_ADDR  0x3F200000 /* For RPI 3B+ */
#define GPIO_BASE_ADDR  0xFE200000 /* For RPI 4B */

/* Covers GPIO pin 23,24,25 */
static volatile uint32_t *gpfsel2;
static volatile uint32_t *gpset0;
static volatile uint32_t *gpclr0;

#define ROW_PERIOD_NS  (1000 * 1000)
#define ROW_BYTE(r)    ((uint8_t)(1 << (r)))
#define COL_BYTE(p)    ((uint8_t)~bitrev8(p))

static uint8_t fb[ELEV_DOT_MAX][ELEV_DOT_ROWS];
static DEFINE_SPINLOCK(fb_lock);
static int cur_row;
static struct hrtimer dot_timer;

static struct file_operations chardev_fops = {
    .write = dot_write,
    .unlocked_ioctl = dot_ioctl,
    .open = dot_open,
    .release = dot_release,
};

static int dot_open(struct inode *inode, struct file *file)
{
    if (atomic_cmpxchg(&already_open, CDEV_NOT_USED, CDEV_EXCLUSIVE_OPEN))
        return -EBUSY;

    try_module_get(THIS_MODULE);

    return SUCCESS;
}

static int dot_release(struct inode *inode, struct file *file)
{
    /* We're now ready for our next caller */
    atomic_set(&already_open, CDEV_NOT_USED);

    /* Decrement the usage count, or else once you opened the file, you will
     * never get rid of the module.
     */
    module_put(THIS_MODULE);

    return SUCCESS;
}

static ssize_t dot_write(struct file *filp, const char __user *buff,
                         size_t len, loff_t *off)
{
    int m, res;
    unsigned long flags;
    uint8_t buf[ELEV_DOT_MAX * ELEV_DOT_ROWS];

    if (len != ELEV_DOT_ROWS && len != sizeof(buf))
        return -EINVAL;

    res = copy_from_user(buf, buff, len);
    if (res > 0) {
        return -EINVAL;
    }

    spin_lock_irqsave(&fb_lock, flags);
    for (m = 0; m < ELEV_DOT_MAX; m++)
        memcpy(fb[m], len == ELEV_DOT_ROWS ? buf : buf + m * ELEV_DOT_ROWS, ELEV_DOT_ROWS);
    spin_unlock_irqrestore(&fb_lock, flags);

    return len;
}

static void dot_shift_byte(uint8_t val)
{
    int i;
    uint8_t gp23val;

    for (i=0; i<8; i++) {
        // set DH to HIGH/LOW
        gp23val = (0x80 & (val << i)) >> 7;
        *gpset0 = gp23val << 23;
        *gpclr0 = (0x1 & !gp23val) << 23;

        *gpset0 = 1 << 24; // set SH_CP to HIGH
        udelay(1);
        *gpclr0 = 1 << 24; // set SH_CP to LOW
    }
}

static void dot_show_row(int r)
{
    int m;
    unsigned long flags;
    uint8_t line[ELEV_DOT_MAX];

    spin_lock_irqsave(&fb_lock, flags);
    for (m = 0; m < ELEV_DOT_MAX; m++)
        line[m] = fb[m][r];
    spin_unlock_irqrestore(&fb_lock, flags);

    for (m = ELEV_DOT_MAX - 1; m >= 0; m--) {
        dot_shift_byte(COL_BYTE(line[m]));
        dot_shift_byte(ROW_BYTE(r));
    }
    *gpset0 = 1 << 25; // set ST_CP to HIGH
    udelay(1);
    *gpclr0 = 1 << 25; // set ST_CP to LOW
}

static void dot_blank(void)
{
    int m;

    for (m = ELEV_DOT_MAX - 1; m >= 0; m--) {
        dot_shift_byte(0xFF);
        dot_shift_byte(0x00);
    }
    *gpset0 = 1 << 25; // set ST_CP to HIGH
    udelay(1);
    *gpclr0 = 1 << 25; // set ST_CP to LOW
}

static enum hrtimer_restart dot_tick(struct hrtimer *t)
{
    dot_show_row(cur_row);
    cur_row = (cur_row + 1) % ELEV_DOT_ROWS;

    hrtimer_forward_now(t, ns_to_ktime(ROW_PERIOD_NS));
    return HRTIMER_RESTART;
}

static ssize_t dot_ioctl(struct file *filp, unsigned int cmd,
                         unsigned long data)
{
    unsigned long flags;

    spin_lock_irqsave(&fb_lock, flags);
    switch (cmd) {
    case ELEV_DOT_CLEAR:
        memset(fb, 0x00, sizeof(fb));
        break;
    case ELEV_DOT_FILL:
        memset(fb, 0xFF, sizeof(fb));
        break;
    }
    spin_unlock_irqrestore(&fb_lock, flags);

    return SUCCESS;
}

static int __init dot_init(void)
{
    /* device file creation code (template) */
    major = register_chrdev(0, DEVICE_NAME, &chardev_fops);

    if (major < 0) {
        pr_alert("Registering char device failed with %d\n", major);
        return major;
    }

    pr_info("I was assigned major number %d.\n", major);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    cls = class_create(DEVICE_NAME);
#else
    cls = class_create(THIS_MODULE, DEVICE_NAME);
#endif
    device_create(cls, NULL, MKDEV(major, 0), NULL, DEVICE_NAME);

    pr_info("Device created on /dev/%s\n", DEVICE_NAME);

    /* gpio code */
    gpfsel2 = (uint32_t*)ioremap(GPIO_BASE_ADDR | 0x08 , 4);
    gpset0 = (uint32_t*)ioremap(GPIO_BASE_ADDR | 0x1C , 4);
    gpclr0 = (uint32_t*)ioremap(GPIO_BASE_ADDR | 0x28 , 4);

    /* FSEL23,24,25 set to OUTPUT */
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 9)) | (1 << 9);
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 12)) | (1 << 12);
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 15)) | (1 << 15);

    /* reset output status */
    *gpclr0 = (1 << 23) | (1 << 24) | (1 << 25);
    dot_blank();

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
    hrtimer_cancel(&dot_timer);

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);

    /* Unregister the device */
    unregister_chrdev(major, DEVICE_NAME);

    dot_blank();

    // clear io mappings
    iounmap(gpfsel2);
    iounmap(gpset0);
    iounmap(gpclr0);
}

module_init(dot_init);
module_exit(dot_exit);

MODULE_LICENSE("GPL");
