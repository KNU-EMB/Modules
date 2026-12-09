#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/uaccess.h>
#include <linux/fs.h>

#include <asm/io.h>

#include <linux/of.h>

#include <linux/jiffies.h>
#include <linux/workqueue.h>
#include <linux/version.h>
#include <linux/semaphore.h>
#include <linux/kfifo.h>
#include <linux/spinlock.h>

#define DEVICE_NAME "button"

#define BUTTON_IN_FLOOR_1 1
#define BUTTON_IN_FLOOR_2 2
#define BUTTON_IN_OPEN 3
#define BUTTON_IN_CLOSE 4
#define BUTTON_OUT1_UP 5
#define BUTTON_OUT2_DOWN 6

#define BUTTON_MASK ((1U << 5) | (1U << 6) | (1U << 12) | (1U << 16) | (1U << 13) | (1U << 26))

#define GPIO_BASE_ADDR 0xFE200000 /* For RPI4B */

static int major;
static struct device *dev;
static struct class *cls;

#define SAMPLE_MS 5
#define DEBOUNCE_MS 30

static void __iomem *gpio_base;
static void __iomem *gpsel0;
static void __iomem *gpsel1;
static void __iomem *gpsel2;
static void __iomem *gplev0;
static void __iomem *gppuppdn0;
static void __iomem *gppuppdn1;

static struct delayed_work sample_work;

static bool test_mode;
module_param(test_mode, bool, 0444);
MODULE_PARM_DESC(test_mode, "Enable virtual button input without GPIO access");

static struct semaphore my_semaphore;
static DEFINE_KFIFO(button_fifo, unsigned char, 32);
static DEFINE_SPINLOCK(button_lock);

static int button_open(struct inode *, struct file *);
static int button_release(struct inode *, struct file *);
static ssize_t button_read(struct file *, char __user *, size_t, loff_t *);
static ssize_t button_write(struct file *, const char __user *, size_t, loff_t *);

static struct file_operations button_fops = {
    .owner = THIS_MODULE,
    .open = button_open,
    .release = button_release,
    .read = button_read,
    .write = button_write,
};

static int button_open(struct inode *inode, struct file *file) {
    pr_info("Device driver %s is opened.\n", DEVICE_NAME);
    return 0;
}

static int button_release(struct inode *inode, struct file *file) {
    pr_info("Device driver %s is closed.\n", DEVICE_NAME);
    return 0;
}

static ssize_t button_read(struct file *filep, char __user *buff, size_t len, loff_t *off) {
    unsigned char event;

    if (len == 0) {
        return 0;
    }

    if (filep->f_flags & O_NONBLOCK) {
        if (down_trylock(&my_semaphore))
            return -EAGAIN;
    } else if (down_interruptible(&my_semaphore)) {
        return -ERESTARTSYS;
    }

    if (!kfifo_out_spinlocked(&button_fifo, &event, 1, &button_lock))
        return -EIO;

    if (copy_to_user(buff, &event, 1))
        return -EFAULT;

    return 1;
}

static int button_event(unsigned char event) {
    if (!kfifo_in_spinlocked(&button_fifo, &event, 1, &button_lock)) {
        pr_warn_ratelimited("Button FIFO is full.\n");
        return -ENOSPC;
    }

    up(&my_semaphore);
    return 0;
}

/* Inject a virtual button event in test mode only. */
static ssize_t button_write(struct file *filep, const char __user *buff, size_t len, loff_t *off) {
    unsigned char event;
    int ret;

    if (!test_mode)
        return -EPERM;

    if (len != 1)
        return -EINVAL;

    if (copy_from_user(&event, buff, 1))
        return -EFAULT;

    if (event < BUTTON_IN_FLOOR_1 || event > BUTTON_OUT2_DOWN)
        return -EINVAL;

    ret = button_event(event);
    if (ret < 0)
        return ret;

    return 1;
}

/* Stable HIGH is released; each button debounces independently. */
struct button_state {
    bool sample_high;
    bool stable_high;
    unsigned long changed_at;
};
static const unsigned int button_pins[] = { 5, 6, 12, 16, 13, 26 };
static struct button_state button_states[] = {
    { true, true, 0 }, { true, true, 0 }, { true, true, 0 },
    { true, true, 0 }, { true, true, 0 }, { true, true, 0 },
};

static void button_sample(uint32_t levels, unsigned long now)
{
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(button_pins); i++) {
        struct button_state *state = &button_states[i];
        bool high = !!(levels & BIT(button_pins[i]));

        if (high != state->sample_high) {
            state->sample_high = high;
            state->changed_at = now;
        }
        if (high == state->stable_high ||
            time_before(now, state->changed_at + msecs_to_jiffies(DEBOUNCE_MS)))
            continue;
        state->stable_high = high;
        if (!high)
            button_event(i + 1);
    }
}

static void button_sample_work(struct work_struct *work)
{
    button_sample(readl(gplev0), jiffies);
    schedule_delayed_work(&sample_work, msecs_to_jiffies(SAMPLE_MS));
}

static void button_gpio_init(void)
{
    /* Direct MMIO polling leaves the kernel GPIO IRQ controller untouched. */
    writel(readl(gpsel0) & ~((7U << 15) | (7U << 18)), gpsel0);
    writel(readl(gpsel1) & ~((7U << 6) | (7U << 9) | (7U << 18)), gpsel1);
    writel(readl(gpsel2) & ~(7U << 18), gpsel2);
    writel((readl(gppuppdn0) & ~((3U << 10) | (3U << 12) |
           (3U << 24) | (3U << 26))) |
           (1U << 10) | (1U << 12) | (1U << 24) | (1U << 26), gppuppdn0);
    writel((readl(gppuppdn1) & ~((3U << 0) | (3U << 20))) |
           (1U << 0) | (1U << 20), gppuppdn1);
}

static int __init button_init(void) {
    int ret;

    if (!test_mode && !of_machine_is_compatible("brcm,bcm2711")) {
        pr_err("Normal mode requires a BCM2711 device.\n");
        return -ENODEV;
    }

    if (!test_mode) {
        /* GPIO address mapping */
        gpio_base = ioremap(GPIO_BASE_ADDR, 0x100);
        if (!gpio_base) {
            return -ENOMEM;
        }

        gpsel0 = gpio_base + 0x00;
        gpsel1 = gpio_base + 0x04;
        gpsel2 = gpio_base + 0x08;
        gplev0 = gpio_base + 0x34;
        gppuppdn0 = gpio_base + 0xE4;
        gppuppdn1 = gpio_base + 0xE8;
    }

    sema_init(&my_semaphore, 0);

    major = register_chrdev(0, DEVICE_NAME, &button_fops);
    if (major < 0) {
        pr_info("Registering button device failed with %d\n", major);
        ret = major;
        goto err_map;
    }

    pr_info("This device was assigned major number %d\n", major);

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

    pr_info("Device created on /dev/%s\n", DEVICE_NAME);

    if (test_mode) {
        pr_info("Button test mode enabled. GPIO polling skipped.\n");
        return 0;
    }

    button_gpio_init();
    INIT_DELAYED_WORK(&sample_work, button_sample_work);
    schedule_delayed_work(&sample_work, msecs_to_jiffies(SAMPLE_MS));

    pr_info("Button polling enabled: sample %d ms, debounce %d ms.\n",
            SAMPLE_MS, DEBOUNCE_MS);
    return 0;

err_class:
    class_destroy(cls);
err_chrdev:
    unregister_chrdev(major, DEVICE_NAME);
err_map:
    if (!test_mode)
        iounmap(gpio_base);
    return ret;
}

static void __exit button_exit(void) {
    if (!test_mode) {
        cancel_delayed_work_sync(&sample_work);
        iounmap(gpio_base);
    }

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
}

module_init(button_init);
module_exit(button_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Elevator push button driver with virtual input test mode");
