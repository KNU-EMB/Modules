#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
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

#include <linux/of.h>

#include <linux/jiffies.h>
#include <linux/workqueue.h>
#include <linux/version.h>
#include <linux/atomic.h>
#include <linux/poll.h>
#include <linux/wait.h>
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

static struct device *gpio_device;
static struct gpio_desc *pins[6];
static unsigned int pins_owned;
static struct gpiod_lookup_table gpio_lookup = {
    .dev_id = "elevator-button",
    .table = {
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 5, "io", 0, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 6, "io", 1, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 12, "io", 2, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 16, "io", 3, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 13, "io", 4, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
        GPIO_LOOKUP_IDX("pinctrl-bcm2711", 26, "io", 5, GPIO_ACTIVE_HIGH | GPIO_PULL_UP),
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
        pins[i] = gpiod_get_index(gpio_device, "io", i, GPIOD_IN);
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
static struct device *dev;
static struct class *cls;

#define SAMPLE_MS 5
#define DEBOUNCE_MS 30

static struct delayed_work sample_work;

static bool test_mode;
module_param(test_mode, bool, 0444);
MODULE_PARM_DESC(test_mode, "Enable virtual button input without GPIO access");

static atomic_t already_open = ATOMIC_INIT(0);
static DECLARE_WAIT_QUEUE_HEAD(button_wait);
static DEFINE_KFIFO(button_fifo, unsigned char, 32);
static DEFINE_SPINLOCK(button_lock);

static __poll_t button_poll(struct file *, poll_table *);
static int button_open(struct inode *, struct file *);
static int button_release(struct inode *, struct file *);
static ssize_t button_read(struct file *, char __user *, size_t, loff_t *);
static ssize_t button_write(struct file *, const char __user *, size_t, loff_t *);

static struct file_operations button_fops = {
    .owner = THIS_MODULE,
    .open = button_open,
    .release = button_release,
    .read = button_read,
    .poll = button_poll,
    .write = button_write,
};

static int button_open(struct inode *inode, struct file *file) {
    if (atomic_cmpxchg(&already_open, 0, 1))
        return -EBUSY;
    return 0;
}

static int button_release(struct inode *inode, struct file *file) {
    atomic_set(&already_open, 0);
    return 0;
}

static bool button_ready(void)
{
    unsigned long flags;
    bool ready;

    spin_lock_irqsave(&button_lock, flags);
    ready = !kfifo_is_empty(&button_fifo);
    spin_unlock_irqrestore(&button_lock, flags);
    return ready;
}

static __poll_t button_poll(struct file *file, poll_table *wait)
{
    poll_wait(file, &button_wait, wait);
    return button_ready() ? EPOLLIN | EPOLLRDNORM : 0;
}

static ssize_t button_read(struct file *filep, char __user *buff, size_t len, loff_t *off)
{
    unsigned char event;
    int ret;

    if (!len)
        return 0;
    for (;;) {
        if (kfifo_out_spinlocked(&button_fifo, &event, 1, &button_lock))
            break;
        if (filep->f_flags & O_NONBLOCK)
            return -EAGAIN;
        ret = wait_event_interruptible(button_wait, button_ready());
        if (ret)
            return ret;
    }
    if (copy_to_user(buff, &event, 1))
        return -EFAULT;
    return 1;
}

static int button_event(unsigned char event) {
    if (!kfifo_in_spinlocked(&button_fifo, &event, 1, &button_lock)) {
        pr_warn_ratelimited("Button FIFO is full.\n");
        return -ENOSPC;
    }

    wake_up_interruptible_poll(&button_wait, EPOLLIN | EPOLLRDNORM);
    return 0;
}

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
    unsigned int i;
    uint32_t levels = 0;

    for (i = 0; i < ARRAY_SIZE(pins); i++)
        if (gpiod_get_value(pins[i]))
            levels |= BIT(button_pins[i]);
    button_sample(levels, jiffies);
    schedule_delayed_work(&sample_work, msecs_to_jiffies(SAMPLE_MS));
}

static int __init button_init(void) {
    int ret;

    if (!test_mode && !of_machine_is_compatible("brcm,bcm2711")) {
        pr_err("Normal mode requires a BCM2711 device.\n");
        return -ENODEV;
    }

    if (!test_mode) {
        ret = request_pins();
        if (ret)
            return ret;
    }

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
        release_pins();
    return ret;
}

static void __exit button_exit(void) {
    if (!test_mode) {
        cancel_delayed_work_sync(&sample_work);
        release_pins();
    }

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
}

module_init(button_init);
module_exit(button_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Elevator push button driver with virtual input test mode");
