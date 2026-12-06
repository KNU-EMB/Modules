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
#include <linux/of_address.h>
#include <linux/of_irq.h>

#include <linux/interrupt.h>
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

#define GPIO_INTC_NAME "brcm,bcm2711-gpio" /* For RPI 4B */

static volatile uint32_t *gpio_base;
static volatile uint32_t *gpsel0;
static volatile uint32_t *gpsel1;
static volatile uint32_t *gpsel2;
static volatile uint32_t *gpfen0;
static volatile uint32_t *gpeds0;
static volatile uint32_t *gppuppdn0;
static volatile uint32_t *gppuppdn1;

static int gpio_virq = -1;

static bool test_mode;
module_param(test_mode, bool, 0444);
MODULE_PARM_DESC(test_mode, "Enable virtual button input without GPIO or IRQ");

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

static irqreturn_t button_irq_handler(int irq, void *dev) {
    uint32_t status = *gpeds0 & BUTTON_MASK;

    if (!status)
        return IRQ_NONE;

    *gpeds0 = status;

    if (status & (1U << 5))
        button_event(BUTTON_IN_FLOOR_1);
    if (status & (1U << 6))
        button_event(BUTTON_IN_FLOOR_2);
    if (status & (1U << 12))
        button_event(BUTTON_IN_OPEN);
    if (status & (1U << 16))
        button_event(BUTTON_IN_CLOSE);
    if (status & (1U << 13))
        button_event(BUTTON_OUT1_UP);
    if (status & (1U << 26))
        button_event(BUTTON_OUT2_DOWN);

    return IRQ_HANDLED;
}

static int register_handler(irqreturn_t (*handler)(int, void *), char *handler_name) {
    int ret, virq;
    struct device_node *intc_node;

    intc_node = of_find_compatible_node(NULL, NULL, GPIO_INTC_NAME);
    if (!intc_node) {
        pr_err("Failed to find %s node.\n", GPIO_INTC_NAME);
        return -ENODEV;
    }

    virq = of_irq_get(intc_node, 0);
    of_node_put(intc_node);

    if (virq <= 0) {
        pr_err("Failed to map virq for GPIO bank 0\n");
        return virq < 0 ? virq : -ENODEV;
    }

    pr_info("GPIO Bank 0 virq mapped to: %d\n", virq);

    ret = request_irq(virq, handler, IRQF_NO_AUTOEN, handler_name, dev);
    if (ret) {
        pr_err("Error %d register virq %d\n", ret, virq);
        return ret;
    }

    return virq;
}

static void button_gpio_init(void) {
    *gpfen0 &= ~BUTTON_MASK;

    /* GPIO5, GPIO6 */
    *gpsel0 &= ~((0x7U << 15) | (0x7U << 18));

    /* GPIO12, GPIO13, GPIO16 */
    *gpsel1 &= ~((0x7U << 6) | (0x7U << 9) | (0x7U << 18));

    /* GPIO26 */
    *gpsel2 &= ~(0x7U << 18);

    /* GPIO5, GPIO6, GPIO12, GPIO13 pull-up */
    *gppuppdn0 &= ~((3U << 10) | (3U << 12) | (3U << 24) | (3U << 26));
    *gppuppdn0 |= (1U << 10) | (1U << 12) | (1U << 24) | (1U << 26);

    /* GPIO16, GPIO26 pull-up */
    *gppuppdn1 &= ~((3U << 0) | (3U << 20));
    *gppuppdn1 |= (1U << 0) | (1U << 20);

    *gpeds0 = BUTTON_MASK;
    *gpfen0 |= BUTTON_MASK;
}

static int __init button_init(void) {
    int ret;

    if (!test_mode && !of_machine_is_compatible("brcm,bcm2711")) {
        pr_err("Normal mode requires a BCM2711 device.\n");
        return -ENODEV;
    }

    sema_init(&my_semaphore, 0);

    major = register_chrdev(0, DEVICE_NAME, &button_fops);
    if (major < 0) {
        pr_info("Registering button device failed with %d\n", major);
        return major;
    }

    pr_info("This device was assigned major number %d\n", major);

    cls = class_create(DEVICE_NAME);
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
        pr_info("Button test mode enabled. GPIO and IRQ skipped.\n");
        return 0;
    }

    /* GPIO address mapping */
    gpio_base = (volatile uint32_t *)ioremap(GPIO_BASE_ADDR, 0x100);
    if (!gpio_base) {
        ret = -ENOMEM;
        goto err_device;
    }

    gpsel0 = gpio_base + 0x00 / 4;
    gpsel1 = gpio_base + 0x04 / 4;
    gpsel2 = gpio_base + 0x08 / 4;
    gpfen0 = gpio_base + 0x58 / 4;
    gpeds0 = gpio_base + 0x40 / 4;
    gppuppdn0 = gpio_base + 0xE4 / 4;
    gppuppdn1 = gpio_base + 0xE8 / 4;

    gpio_virq = register_handler(button_irq_handler, "button_irq");
    if (gpio_virq < 0) {
        pr_err("Module cannot be initialized\n");
        ret = gpio_virq;
        goto err_gpio;
    }

    button_gpio_init();
    enable_irq(gpio_virq);

    pr_info("Button normal mode enabled.\n");
    return 0;

err_gpio:
    iounmap((void *)gpio_base);
err_device:
    device_destroy(cls, MKDEV(major, 0));
err_class:
    class_destroy(cls);
err_chrdev:
    unregister_chrdev(major, DEVICE_NAME);
    return ret;
}

static void unregister_handler(int virq) {
    free_irq(virq, dev);
}

static void __exit button_exit(void) {
    if (!test_mode) {
        *gpfen0 &= ~BUTTON_MASK;
        *gpeds0 = BUTTON_MASK;

        unregister_handler(gpio_virq);
        iounmap((void *)gpio_base);
    }

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
}

module_init(button_init);
module_exit(button_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Elevator push button driver with virtual input test mode");
