
#include <linux/atomic.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/version.h>

#define DEVICE_NAME "buzzer"
#define GPIO_BASE_ADDR 0xFE200000
#define BUZZER_PIN 22

static int major;
static struct class *cls;
static struct device *dev;
static atomic_t already_open = ATOMIC_INIT(0);

static void __iomem *gpfsel2;
static void __iomem *gpset0;
static void __iomem *gpclr0;

/* 디바이스 열기 */
static int buzzer_open(struct inode *inode,
                       struct file *file)
{
    if (atomic_cmpxchg(&already_open, 0, 1))
        return -EBUSY;

    pr_info("Buzzer Opened\n");
    return 0;
}

/* 디바이스 닫기 */
static int buzzer_release(struct inode *inode,
                          struct file *file)
{
    writel(1 << BUZZER_PIN, gpclr0);
    /* Complete OFF at the peripheral before another opener can take over. */
    readl(gpfsel2);
    atomic_set(&already_open, 0);

    pr_info("Buzzer Closed\n");
    return 0;
}

/* 부저 ON/OFF */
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
        // GPIO 22 HIGH
        writel(1 << BUZZER_PIN, gpset0);
    }
    else if(value == 0){
        // GPIO 22 LOW
        writel(1 << BUZZER_PIN, gpclr0);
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

/* 초기화 */
static int __init buzzer_init(void)
{
    uint32_t value;
    int ret;

    if (!of_machine_is_compatible("brcm,bcm2711"))
        return -ENODEV;

    /* GPIO 주소 매핑 */
    gpfsel2 = ioremap(GPIO_BASE_ADDR + 0x08, 4);
    gpset0 = ioremap(GPIO_BASE_ADDR + 0x1C, 4);
    gpclr0 = ioremap(GPIO_BASE_ADDR + 0x28, 4);

    if(!gpfsel2 || !gpset0 || !gpclr0){
        ret = -ENOMEM;
        goto err_map;
    }

    /* 초기 출력 LOW */
    writel(1 << BUZZER_PIN, gpclr0);

    /* GPIO 22 출력 모드 설정 */
    value = readl(gpfsel2);
    value = (value & ~(0x7 << 6)) | (0x1 << 6);
    writel(value, gpfsel2);

    /* 캐릭터 디바이스 등록 */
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
    if(gpfsel2) iounmap(gpfsel2);
    if(gpset0) iounmap(gpset0);
    if(gpclr0) iounmap(gpclr0);

    return ret;
}

/* 모듈 해제 */
static void __exit buzzer_exit(void)
{
    writel(1 << BUZZER_PIN, gpclr0);

    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);

    iounmap(gpfsel2);
    iounmap(gpset0);
    iounmap(gpclr0);

    pr_info("Buzzer Driver Removed\n");
}

module_init(buzzer_init);
module_exit(buzzer_exit);

MODULE_LICENSE("GPL");

MODULE_DESCRIPTION("GPIO22 active buzzer for the two-floor elevator");
