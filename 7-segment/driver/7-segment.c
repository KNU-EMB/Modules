#include <linux/atomic.h>
#include <linux/cdev.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/types.h>
#include <linux/uaccess.h>
//#include <linux/version.h>

#include <asm/uaccess.h>
#include <asm/errno.h>
#include <asm/io.h>

#define DEVICE_NAME "7segment"
#define GPIO_BASE_ADDR 0xFE200000 /*For RPI4B*/

/* Device drvier function Prototypes */
static int sseg_open(struct inode *, struct file *);
static int sseg_release(struct inode *, struct file *);
static ssize_t sseg_write(struct file *, const char __user *, size_t, loff_t *);
static ssize_t sseg_ioctl(struct file*, unsigned int, unsigned long);

/* Device Info*/
static int major;
static struct class *cls;

/* Covers GPIO pin 17(DS), 18(ST), 27(SH)*/
static volatile uint32_t *gpfsell;
static volatile uint32_t *gpfsel2;
static volatile uint32_t *gpset0;
static volatile uint32_t *gpclr0; //volatile 컴퓨터가 스스로 최적화 하는거 방지

static struct file_operations sseg_fops = {
    .open = sseg_open,
    .release = sseg_release,
    .write = sseg_write,
    .unlocked_ioctl = sseg_ioctl,
};

#define SSEG_MAGIC 0xBC
#define SSEG_SET_ALL _IO(SSEG_MAGIC, 0)
#define SSEG_CLEAR_ALL _IO(SSEG_MAGIC, 1)


static int sseg_open(struct inode *inode, struct file *file)
{
    pr_info("Device driver %s is Opend.\n", DEVICE_NAME);

    return 0;
}

static int sseg_release(struct inode *inode, struct file *file)
{
    pr_info("Device driver %s is Close.\n", DEVICE_NAME);

    return 0;
}

//입력 받은 층
static ssize_t sseg_write(struct file *filep,
                          const char __user *buff,
                          size_t len, loff_t *off)
{
    int i;
    uint8_t byteval, segval, gp17val;

    static uint8_t dec_to_seg[] = {
        0x3F, 0x06, 0x5B, 0x4F, 0x66,
        0x6D, 0x7D, 0x07, 0x7F, 0x6F
    };

    if(len != 1)
        return -EINVAL;

    if(copy_from_user(&byteval, buff, 1))
        return -EFAULT;

    // 1층과 2층만 허용
    if(byteval < 1 || byteval > 2)
        return -EINVAL;

    segval = dec_to_seg[byteval];

    for(i = 0; i < 8; i++){

        // DS데이터 전달
        gp17val = (0x80 & (segval << i)) >> 7;

        *gpset0 = gp17val << 17;
        *gpclr0 = (!gp17val) << 17;

        // SH클럭
        *gpset0 = 1 << 27;
        udelay(1);
        *gpclr0 = 1 << 27;
    }

    // 8비트 전달 완료 후 ST 클럭
    *gpset0 = 1 << 18;
    udelay(1);
    *gpclr0 = 1 << 18;

    return len;
}

static ssize_t sseg_ioctl(struct file* filp, unsigned int cmd, unsigned long data)
{
    int i;
    uint8_t segval, gp17val;
    
    static uint8_t onoff_to_seg[]={0x00, 0xFF};

    switch(cmd){
        case SSEG_SET_ALL:
        //모든 7세그먼트 비트 1
            segval = onoff_to_seg[1];
            break;
        case SSEG_CLEAR_ALL:
        //모든 7세그먼트 비트 0
            segval = onoff_to_seg[0];
            break;
    }

    for(i=0; i<8; i++){
        //set DS to HIGH/LOW(0 or 1)
        gp17val = (0x80 & (segval << i)) >> 7; //bit b7 -> bit b0로 이동
        *gpset0 = gp17val << 17; //DS HIGH
        *gpclr0 = (0x1 & !gp17val) << 17;//첫번째 비트만 1로 남기고 나머지 0으로 한 다음 엔드 연산


        *gpset0 = 1 << 27; //SH HIGH : GPIO 27번 핀 사용
        udelay(1);
        *gpclr0 = 1 << 27; //SH LOW

        *gpset0 = 1 << 18; //GPIO 18번 핀 사용
        udelay(1);
        *gpclr0 = 1 << 18;
    }

    return 0;
}

//캐릭터 디바이스를 커널에 등록하는 함수
static int __init sseg_init(void)
{
    major = register_chrdev(0, DEVICE_NAME, &sseg_fops);
    if(major<0){
        pr_info("Registrering led failed with %d\n", major);
        return major;
    }
    pr_info("This device was assigned major number %d\n", major);

    //디바이스 클래스 인스턴스 생성
    cls = class_create(DEVICE_NAME);

    device_create(cls, NULL, MKDEV(major, 0), NULL, DEVICE_NAME);
    
    pr_info("Device created on /dev/%s \n", DEVICE_NAME);

    /* GPIO address mapping */
    gpfsell = (uint32_t*)ioremap(GPIO_BASE_ADDR + 0x04, 4);
    gpfsel2 = (uint32_t*)ioremap(GPIO_BASE_ADDR + 0x08, 4);
    gpset0 = (uint32_t*)ioremap(GPIO_BASE_ADDR + 0x1C, 4);
    gpclr0 = (uint32_t*)ioremap(GPIO_BASE_ADDR + 0x28, 4);

    /* FSEL 17,18,27*/
    *gpfsell = (*gpfsell & ~(0x7 << 21)) | (0x1 <<21);
    *gpfsell = (*gpfsell & ~(0x7 << 24)) | (0x1 <<24);
    *gpfsel2 = (*gpfsel2 & ~(0x7 << 21)) | (0x1 <<21);

    /* GPFSELL1 setting FSELL18 bits 26-24 to 001 */
    //GPFSELL1 의 26-24 비트를 0으로 clear
    //((GPFSELL value) & ~(0x7 << 24)) | (0x1 << 24)
    *gpclr0 = (1 << 17) | (1 << 18) | (1 << 27);
    return 0;
}

//해제는 생성과 반대순서로 작업됨
static void __exit sseg_exit(void)
{
    device_destroy(cls, MKDEV(major, 0));
    class_destroy(cls);
    unregister_chrdev(major, DEVICE_NAME);
    //매핑 해제 요청
    iounmap(gpfsell);
    iounmap(gpfsel2);
    iounmap(gpset0);
    iounmap(gpclr0);
}


//커널이 새롭게 정의된 init, exit 알 수 있도록 구현
module_init(sseg_init);
module_exit(sseg_exit);

MODULE_LICENSE("GPL");
