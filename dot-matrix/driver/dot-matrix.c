#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/atomic.h>
#include <linux/bitrev.h>
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/printk.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#include <asm/uaccess.h>

#include <linux/ioctl.h>

#define DOT_MATRIX_DEV    "/dev/dot-matrix"
#define DOT_MATRIX_ROWS   8
#define DOT_MATRIX_MAX    3
#define DOT_MATRIX_MAGIC  0xBD
#define DOT_MATRIX_CLEAR  _IO(DOT_MATRIX_MAGIC, 0)
#define DOT_MATRIX_FILL   _IO(DOT_MATRIX_MAGIC, 1)

static void dot_blank(void);
static int dot_open(struct inode *, struct file *);
static int dot_release(struct inode *, struct file *);
static ssize_t dot_write(struct file *, const char __user *, size_t, loff_t *);
static long dot_ioctl(struct file *filp, unsigned int, unsigned long);

#define SUCCESS      0
#define DEVICE_NAME  "dot-matrix"

enum {
    CDEV_NOT_USED = 0,
    CDEV_EXCLUSIVE_OPEN = 1,
};

static atomic_t already_open = ATOMIC_INIT(CDEV_NOT_USED);

static struct device *gpio_device;
static struct gpio_desc *pins[3];
static unsigned int pins_owned;
static struct gpiod_lookup_table gpio_lookup = {
    .dev_id = "elevator-dot-matrix",
    .table = {
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 23, "io", 0, GPIO_ACTIVE_HIGH),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 24, "io", 1, GPIO_ACTIVE_HIGH),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 25, "io", 2, GPIO_ACTIVE_HIGH),
        { }
    },
};

static void release_pins(void)
{
    while (pins_owned)
        gpiod_put(pins[--pins_owned]);
    if (gpio_device) {
        root_device_unregister(gpio_device);
        gpio_device = NULL;
    }
    gpiod_remove_lookup_table(&gpio_lookup);
}

static int request_pins(void)
{
    int ret;
    unsigned int i;

    gpiod_add_lookup_table(&gpio_lookup);
    gpio_device = root_device_register(gpio_lookup.dev_id);
    if (IS_ERR(gpio_device)) {
        ret = PTR_ERR(gpio_device);
        gpio_device = NULL;
        goto fail;
    }
    for (i = 0; i < ARRAY_SIZE(pins); i++) {
        pins[i] = gpiod_get_index(gpio_device, "io", i, GPIOD_OUT_LOW);
        if (IS_ERR(pins[i])) {
            ret = PTR_ERR(pins[i]);
            goto fail;
        }
        pins_owned++;
        if (gpiod_cansleep(pins[i])) {
            ret = -EOPNOTSUPP;
            goto fail;
        }
    }
    return 0;
fail:
    release_pins();
    return ret;
}

static int major;

static struct class *cls;

#define ROW_PERIOD_NS  (1000 * 1000)
#define ROW_BYTE(r)    ((uint8_t)(1 << (r)))
#define COL_BYTE(p)    ((uint8_t)~bitrev8(p))

static uint8_t fb[DOT_MATRIX_MAX][DOT_MATRIX_ROWS];
static DEFINE_SPINLOCK(fb_lock);
static int cur_row;
static struct hrtimer dot_timer;

static const struct file_operations chardev_fops = {
    .owner = THIS_MODULE,
    .write = dot_write,
    .unlocked_ioctl = dot_ioctl,
    .open = dot_open,
    .release = dot_release,
};

static int dot_open(struct inode *inode, struct file *file)
{
    if (atomic_cmpxchg(&already_open, CDEV_NOT_USED, CDEV_EXCLUSIVE_OPEN))
        return -EBUSY;

    return SUCCESS;
}

static int dot_release(struct inode *inode, struct file *file)
{

    hrtimer_cancel(&dot_timer);
    memset(fb, 0, sizeof(fb));
    dot_blank();
    cur_row = 0;
    hrtimer_start(&dot_timer, ns_to_ktime(ROW_PERIOD_NS), HRTIMER_MODE_REL);
    atomic_set(&already_open, CDEV_NOT_USED);

    return SUCCESS;
}

static ssize_t dot_write(struct file *filp, const char __user *buff,
                         size_t len, loff_t *off)
{
    int m, res;
    unsigned long flags;
    uint8_t buf[DOT_MATRIX_MAX * DOT_MATRIX_ROWS];

    if (len != DOT_MATRIX_ROWS && len != sizeof(buf))
        return -EINVAL;

    res = copy_from_user(buf, buff, len);
    if (res > 0) {
        return -EFAULT;
    }

    spin_lock_irqsave(&fb_lock, flags);
    for (m = 0; m < DOT_MATRIX_MAX; m++)
        memcpy(fb[m], len == DOT_MATRIX_ROWS ? buf : buf + m * DOT_MATRIX_ROWS, DOT_MATRIX_ROWS);
    spin_unlock_irqrestore(&fb_lock, flags);

    return len;
}

static void dot_shift_byte(uint8_t val)
{
    int i;
    uint8_t gp23val;

    for (i=0; i<8; i++) {

        gp23val = (0x80 & (val << i)) >> 7;
        gpiod_set_value(pins[0], gp23val);
        udelay(1);

        gpiod_set_value(pins[1], 1);
        udelay(1);
        gpiod_set_value(pins[1], 0);
    }
}

static void dot_show_row(int r)
{
    int m;
    unsigned long flags;
    uint8_t line[DOT_MATRIX_MAX];

    spin_lock_irqsave(&fb_lock, flags);
    for (m = 0; m < DOT_MATRIX_MAX; m++)
        line[m] = fb[m][r];
    spin_unlock_irqrestore(&fb_lock, flags);

    for (m = DOT_MATRIX_MAX - 1; m >= 0; m--) {
        dot_shift_byte(COL_BYTE(line[m]));
        dot_shift_byte(ROW_BYTE(r));
    }
    gpiod_set_value(pins[2], 1);
    udelay(1);
    gpiod_set_value(pins[2], 0);
}

static void dot_blank(void)
{
    int m;

    for (m = DOT_MATRIX_MAX - 1; m >= 0; m--) {
        dot_shift_byte(0xFF);
        dot_shift_byte(0x00);
    }
    gpiod_set_value(pins[2], 1);
    udelay(1);
    gpiod_set_value(pins[2], 0);
}

static enum hrtimer_restart dot_tick(struct hrtimer *t)
{
    dot_show_row(cur_row);
    cur_row = (cur_row + 1) % DOT_MATRIX_ROWS;

    hrtimer_forward_now(t, ns_to_ktime(ROW_PERIOD_NS));
    return HRTIMER_RESTART;
}

static long dot_ioctl(struct file *filp, unsigned int cmd,
                         unsigned long data)
{
    unsigned long flags;

    if (cmd != DOT_MATRIX_CLEAR && cmd != DOT_MATRIX_FILL)
        return -ENOTTY;

    spin_lock_irqsave(&fb_lock, flags);
    switch (cmd) {
    case DOT_MATRIX_CLEAR:
        memset(fb, 0x00, sizeof(fb));
        break;
    case DOT_MATRIX_FILL:
        memset(fb, 0xFF, sizeof(fb));
        break;
    }
    spin_unlock_irqrestore(&fb_lock, flags);

    return SUCCESS;
}

static int __init dot_init(void)
{
    struct device *dev;
    int ret;

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;

    ret = request_pins();
    if (ret)
        return ret;
    dot_blank();

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
    hrtimer_setup(&dot_timer, dot_tick, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
#else
    hrtimer_init(&dot_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
    dot_timer.function = dot_tick;
#endif
    hrtimer_start(&dot_timer, ns_to_ktime(ROW_PERIOD_NS), HRTIMER_MODE_REL);

    major = register_chrdev(0, DEVICE_NAME, &chardev_fops);
    if (major < 0) {
        ret = major;
        goto err_timer;
    }
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    cls = class_create(DEVICE_NAME);
#else
    cls = class_create(THIS_MODULE, DEVICE_NAME);
#endif
    if (IS_ERR(cls)) {
        ret = PTR_ERR(cls);
        goto err_chrdev;
    }
    dev = device_create(cls, NULL, MKDEV(major, 0), NULL, DEVICE_NAME);
    if (IS_ERR(dev)) {
        ret = PTR_ERR(dev);
        goto err_class;
    }
    pr_info("Dot matrix ready on /dev/%s\n", DEVICE_NAME);
    return 0;

err_class:
    class_destroy(cls);
err_chrdev:
    unregister_chrdev(major, DEVICE_NAME);
err_timer:
    hrtimer_cancel(&dot_timer);
    dot_blank();
    release_pins();
    return ret;
}

static void __exit dot_exit(void)
{
    hrtimer_cancel(&dot_timer);

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);

    unregister_chrdev(major, DEVICE_NAME);

    dot_blank();

    release_pins();
}

module_init(dot_init);
module_exit(dot_exit);

MODULE_LICENSE("GPL");

MODULE_DESCRIPTION("Three chained 788BS elevator dot-matrix displays");
