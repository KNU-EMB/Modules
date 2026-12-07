#ifndef ELEV_DOT_H
#define ELEV_DOT_H

#ifdef __KERNEL__
#include <linux/ioctl.h>
#else
#include <sys/ioctl.h>
#endif

#define ELEV_DOT_DEV    "/dev/elev_dot"
#define ELEV_DOT_ROWS   8
#define ELEV_DOT_MAX    3

#define ELEV_DOT_MAGIC  0xBD
#define ELEV_DOT_CLEAR  _IO(ELEV_DOT_MAGIC, 0)
#define ELEV_DOT_FILL   _IO(ELEV_DOT_MAGIC, 1)

#endif
