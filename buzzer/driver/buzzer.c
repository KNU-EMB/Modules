#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>

#include <linux/atomic.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/uaccess.h>

#include <linux/of.h>
#include <linux/version.h>

#define DEVICE_NAME "buzzer"
#define BUZZER_PIN 22

static struct device *gpio_device;
static struct gpio_desc *pins[1];
static unsigned int pins_owned;
static struct gpiod_lookup_table gpio_lookup = {
    .dev_id = "elevator-buzzer",
    .table = {
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 22, "io", 0, GPIO_ACTIVE_HIGH),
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
    gpiod_set_value(pins[0], 0);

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

        gpiod_set_value(pins[0], 1);
    }
    else if(value == 0){

        gpiod_set_value(pins[0], 0);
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

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;


    ret = request_pins();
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
    release_pins();

    return ret;
}

static void __exit buzzer_exit(void)
{
    gpiod_set_value(pins[0], 0);

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);

    release_pins();

    pr_info("Buzzer Driver Removed\n");
}

module_init(buzzer_init);
module_exit(buzzer_exit);

MODULE_LICENSE("GPL");

MODULE_DESCRIPTION("GPIO22 active buzzer for the two-floor elevator");
