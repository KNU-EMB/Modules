#include <linux/atomic.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/uaccess.h>

#include <linux/version.h>

#include "../../common/bcm2711_gpio.h"

#define DEVICE_NAME "buzzer"
#define BUZZER_PIN 22

static struct bcm2711_gpio gpio;

static int major;
static struct class *cls;
static struct device *dev;
static atomic_t already_open = ATOMIC_INIT(0);

static int buzzer_open(struct inode *inode,
                       struct file *file)
{
    if (atomic_cmpxchg(&already_open, 0, 1))
        return -EBUSY;

    pr_info("Buzzer Opened\n");
    return 0;
}

static int buzzer_release(struct inode *inode,
                          struct file *file)
{
    bcm2711_gpio_write(&gpio, BUZZER_PIN, 0);

    atomic_set(&already_open, 0);

    pr_info("Buzzer Closed\n");
    return 0;
}

static ssize_t buzzer_write(struct file *file,
                            const char __user *buff,
                            size_t len, loff_t *off)
{
    uint8_t value;

    if(len != 1)
        return -EINVAL;

    if(copy_from_user(&value, buff, 1))
        return -EFAULT;

    if(value == 1){

        bcm2711_gpio_write(&gpio, BUZZER_PIN, 1);
    }
    else if(value == 0){

        bcm2711_gpio_write(&gpio, BUZZER_PIN, 0);
    }
    else{
        return -EINVAL;
    }

    return len;
}

static struct file_operations buzzer_fops = {
    .owner = THIS_MODULE,
    .open = buzzer_open,
    .release = buzzer_release,
    .write = buzzer_write,
};

static int __init buzzer_init(void)
{
    int ret;

    ret = bcm2711_gpio_setup(&gpio, BIT(BUZZER_PIN), true);
    if (ret)
        return ret;

    major = register_chrdev(0, DEVICE_NAME,
                            &buzzer_fops);

    if(major < 0){
        ret = major;
        goto err_map;
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
    cls = class_create(DEVICE_NAME);
#else
    cls = class_create(THIS_MODULE, DEVICE_NAME);
#endif

    if(IS_ERR(cls)){
        ret = PTR_ERR(cls);
        goto err_chrdev;
    }

    dev = device_create(cls, NULL,
                        MKDEV(major, 0),
                        NULL, DEVICE_NAME);

    if(IS_ERR(dev)){
        ret = PTR_ERR(dev);
        goto err_class;
    }

    pr_info("Buzzer Driver Initialized\n");

    return 0;

err_class:
    class_destroy(cls);

err_chrdev:
    unregister_chrdev(major, DEVICE_NAME);

err_map:
    bcm2711_gpio_release(&gpio);

    return ret;
}

static void __exit buzzer_exit(void)
{
    bcm2711_gpio_write(&gpio, BUZZER_PIN, 0);

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);

    bcm2711_gpio_release(&gpio);

    pr_info("Buzzer Driver Removed\n");
}

module_init(buzzer_init);
module_exit(buzzer_exit);

MODULE_LICENSE("GPL");

MODULE_DESCRIPTION("GPIO22 active buzzer for the two-floor elevator");
