/* Three common-cathode displays: GPIO17 -> U1 -> U2 -> U3. */
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#include "sseg.h"

#define DEVICE_NAME "7segment"
#define GPIO_BASE_ADDR 0xFE200000
#define DS_PIN 17
#define SH_PIN 27
#define ST_PIN 18
#define SSEG_COUNT 3

static int major;
static struct class *cls;
static void __iomem *gpfsel1;
static void __iomem *gpfsel2;
static void __iomem *gpset0;
static void __iomem *gpclr0;
static DEFINE_MUTEX(sseg_lock);

static void sseg_shift_byte(uint8_t value)
{
    int bit;

    for (bit = 7; bit >= 0; bit--) {
        writel(BIT(DS_PIN), (value & BIT(bit)) ? gpset0 : gpclr0);
        udelay(1);
        writel(BIT(SH_PIN), gpset0);
        udelay(1);
        writel(BIT(SH_PIN), gpclr0);
    }
}

/* Serialize the entire chain transaction, including the only latch edge. */
static void sseg_display(uint8_t pattern)
{
    int display;

    mutex_lock(&sseg_lock);
    for (display = 0; display < SSEG_COUNT; display++)
        sseg_shift_byte(pattern);
    writel(BIT(ST_PIN), gpset0);
    udelay(1);
    writel(BIT(ST_PIN), gpclr0);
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

static const struct file_operations sseg_fops = {
    .owner = THIS_MODULE,
    .write = sseg_write,
    .unlocked_ioctl = sseg_ioctl,
};

static int __init sseg_init(void)
{
    struct device *dev;
    int ret;

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;

    gpfsel1 = ioremap(GPIO_BASE_ADDR + 0x04, 4);
    gpfsel2 = ioremap(GPIO_BASE_ADDR + 0x08, 4);
    gpset0 = ioremap(GPIO_BASE_ADDR + 0x1C, 4);
    gpclr0 = ioremap(GPIO_BASE_ADDR + 0x28, 4);
    if (!gpfsel1 || !gpfsel2 || !gpset0 || !gpclr0) {
        ret = -ENOMEM;
        goto err_map;
    }
    writel(BIT(DS_PIN) | BIT(SH_PIN) | BIT(ST_PIN), gpclr0);
    writel((readl(gpfsel1) & ~((7U << 21) | (7U << 24))) |
           (1U << 21) | (1U << 24), gpfsel1);
    writel((readl(gpfsel2) & ~(7U << 21)) | (1U << 21), gpfsel2);
    sseg_display(0x06); /* Initial floor 1, on all three displays. */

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
err_map:
    if (gpclr0) iounmap(gpclr0);
    if (gpset0) iounmap(gpset0);
    if (gpfsel2) iounmap(gpfsel2);
    if (gpfsel1) iounmap(gpfsel1);
    return ret;
}

static void __exit sseg_exit(void)
{
    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
    sseg_display(0x00);
    iounmap(gpclr0);
    iounmap(gpset0);
    iounmap(gpfsel2);
    iounmap(gpfsel1);
}

module_init(sseg_init);
module_exit(sseg_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Three chained 74HC595 elevator floor displays");
