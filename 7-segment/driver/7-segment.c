#include <linux/atomic.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/init.h>

#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#include <linux/ioctl.h>

#define SSEG_MAGIC 0xBC
#define SSEG_SET_ALL _IO(SSEG_MAGIC, 0)
#define SSEG_CLEAR_ALL _IO(SSEG_MAGIC, 1)

#define DEVICE_NAME "7-segment"
#define DS_PIN 17
#define SH_PIN 27
#define ST_PIN 18
#define SSEG_COUNT 3

static struct device *gpio_device;
static struct gpio_desc *pins[3];
static unsigned int pins_owned;
static struct gpiod_lookup_table gpio_lookup = {
    .dev_id = "elevator-7-segment",
    .table = {
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 17, "io", 0, GPIO_ACTIVE_HIGH),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 27, "io", 1, GPIO_ACTIVE_HIGH),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 18, "io", 2, GPIO_ACTIVE_HIGH),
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
static DEFINE_MUTEX(sseg_lock);
static atomic_t already_open = ATOMIC_INIT(0);

static void sseg_shift_byte(uint8_t value)
{
    int bit;

    for (bit = 7; bit >= 0; bit--) {
        gpiod_set_value(pins[0], !!(value & BIT(bit)));
        udelay(1);
        gpiod_set_value(pins[1], 1);
        udelay(1);
        gpiod_set_value(pins[1], 0);
    }
}

static void sseg_display(uint8_t pattern)
{
    int display;

    mutex_lock(&sseg_lock);
    for (display = 0; display < SSEG_COUNT; display++)
        sseg_shift_byte(pattern);
    gpiod_set_value(pins[2], 1);
    udelay(1);
    gpiod_set_value(pins[2], 0);
    mutex_unlock(&sseg_lock);
}

static ssize_t sseg_write(struct file *file, const char __user *buff,
                          size_t len, loff_t *off)
{
    uint8_t floor;

    if (len != 1)
        return -EINVAL;
    if (copy_from_user(&floor, buff, 1))
        return -EFAULT;
    if (floor != 1 && floor != 2)
        return -EINVAL;
    sseg_display(floor == 1 ? 0x06 : 0x5B);
    return 1;
}

static long sseg_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    switch (cmd) {
    case SSEG_SET_ALL:
        sseg_display(0xFF);
        return 0;
    case SSEG_CLEAR_ALL:
        sseg_display(0x00);
        return 0;
    default:
        return -ENOTTY;
    }
}

static int sseg_open(struct inode *inode, struct file *file)
{
    return atomic_cmpxchg(&already_open, 0, 1) ? -EBUSY : 0;
}

static int sseg_release(struct inode *inode, struct file *file)
{
    sseg_display(0x00);
    atomic_set(&already_open, 0);
    return 0;
}

static const struct file_operations sseg_fops = {
    .owner = THIS_MODULE,
    .open = sseg_open,
    .release = sseg_release,
    .write = sseg_write,
    .unlocked_ioctl = sseg_ioctl,
};

static int __init sseg_init(void)
{
    struct device *dev;
    int ret;

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;

    ret = request_pins();
    if (ret)
        return ret;
    sseg_display(0x06);

    major = register_chrdev(0, DEVICE_NAME, &sseg_fops);
    if (major < 0) {
        ret = major;
        goto err_blank;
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
    pr_info("7-segment ready: three displays on /dev/%s\n", DEVICE_NAME);
    return 0;

err_class:
    class_destroy(cls);
err_chrdev:
    unregister_chrdev(major, DEVICE_NAME);
err_blank:
    sseg_display(0x00);
    release_pins();
    return ret;
}

static void __exit sseg_exit(void)
{
    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
    sseg_display(0x00);
    release_pins();
}

module_init(sseg_init);
module_exit(sseg_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Three chained 74HC595 elevator floor displays");
