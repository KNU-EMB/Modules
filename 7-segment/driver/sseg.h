#ifndef SSEG_H
#define SSEG_H
#ifdef __KERNEL__
#include <linux/ioctl.h>
#else
#include <sys/ioctl.h>
#endif
#define SSEG_MAGIC 0xBC
#define SSEG_SET_ALL _IO(SSEG_MAGIC, 0)
#define SSEG_CLEAR_ALL _IO(SSEG_MAGIC, 1)
#endif
