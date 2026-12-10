#define _POSIX_C_SOURCE 200809L
#include "application.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* Existing driver ABI; no GPIO access or kernel headers are needed here. */
#define SEGMENT_CLEAR _IO(0xBC, 1)
#define DOT_CLEAR _IO(0xBD, 0)

static int command_write(int fd, const void *data, size_t size)
{
    ssize_t result;

    do {
        result = write(fd, data, size);
    } while (result < 0 && errno == EINTR);
    if (result < 0)
        return -1;
    if ((size_t)result != size) {
        /* A driver write is one command, not a byte stream. */
        errno = EIO;
        return -1;
    }
    return 0;
}

static int clear_display(int fd, unsigned long cmd)
{
    int result;

    do {
        result = ioctl(fd, cmd, 0);
    } while (result < 0 && errno == EINTR);
    return result;
}

int devices_close(struct devices *d)
{
    uint8_t off = 0;
    int result = 0;

    if (d->mock) {
        puts("OUTPUT cleared");
        return 0;
    }
    if (d->buzzer >= 0 && command_write(d->buzzer, &off, 1) < 0) {
        perror("stop /dev/buzzer");
        result = -1;
    }
    if (d->dot >= 0 && clear_display(d->dot, DOT_CLEAR) < 0) {
        perror("clear /dev/dot-matrix");
        result = -1;
    }
    if (d->segment >= 0 && clear_display(d->segment, SEGMENT_CLEAR) < 0) {
        perror("clear /dev/7-segment");
        result = -1;
    }
    int *fds[] = {&d->dot, &d->segment, &d->buzzer, &d->button};
    for (unsigned i = 0; i < sizeof(fds) / sizeof(fds[0]); i++) {
        if (*fds[i] >= 0) {
            if (close(*fds[i]) < 0) {
                perror("close device");
                result = -1;
            }
            *fds[i] = -1;
        }
    }
    d->button_locked = false;
    return result;
}

int devices_open(struct devices *d, bool mock)
{
    int saved_errno;

    memset(d, 0, sizeof(*d));
    d->button = d->buzzer = d->segment = d->dot = -1;
    d->mock = mock;
    if (mock)
        return 0;

    d->button = open("/dev/button", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (d->button < 0) {
        perror("open /dev/button");
        goto fail;
    }
    /* Cooperative lock prevents two application instances consuming one FIFO. */
    if (flock(d->button, LOCK_EX | LOCK_NB) < 0) {
        perror("lock /dev/button (another application may be running)");
        goto fail;
    }
    d->button_locked = true;
    d->buzzer = open("/dev/buzzer", O_WRONLY | O_CLOEXEC);
    if (d->buzzer < 0) {
        perror("open /dev/buzzer");
        goto fail;
    }
    /* Acquire both exclusive outputs before touching the shared segment device. */
    d->dot = open("/dev/dot-matrix", O_WRONLY | O_CLOEXEC);
    if (d->dot < 0) {
        perror("open /dev/dot-matrix");
        goto fail;
    }
    d->segment = open("/dev/7-segment", O_WRONLY | O_CLOEXEC);
    if (d->segment < 0) {
        perror("open /dev/7-segment");
        goto fail;
    }
    return 0;

fail:
    saved_errno = errno;
    devices_close(d);
    errno = saved_errno;
    return -1;
}

int devices_button(struct devices *d, unsigned *event)
{
    uint8_t value;
    ssize_t result = read(d->button, &value, 1);

    if (result == 1) {
        *event = value;
        return 1;
    }
    if (result < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
        return 0;
    if (result == 0)
        errno = EIO;
    return -1;
}

int devices_render(struct devices *d, const struct elevator *e, uint64_t now)
{
    uint8_t value, frame[24];

    elevator_frame(e, now, frame);
    if (!d->rendered || d->shown_buzzer != e->buzzer) {
        value = e->buzzer ? 1 : 0;
        if (d->mock) {
            printf("OUTPUT buzzer=%s\n", value ? "ON" : "OFF");
        } else if (command_write(d->buzzer, &value, 1) < 0) {
            perror("write /dev/buzzer");
            return -1;
        }
        d->shown_buzzer = e->buzzer;
    }
    if (!d->rendered || d->shown_floor != e->floor) {
        value = (uint8_t)e->floor;
        if (d->mock) {
            printf("OUTPUT floor=%u\n", value);
        } else if (command_write(d->segment, &value, 1) < 0) {
            perror("write /dev/7-segment");
            return -1;
        }
        d->shown_floor = e->floor;
    }
    if (!d->rendered || memcmp(d->shown_frame, frame, sizeof(frame))) {
        if (d->mock) {
            printf("OUTPUT dot=");
            for (unsigned i = 0; i < sizeof(frame); i++)
                printf("%02x", frame[i]);
            putchar('\n');
        } else if (command_write(d->dot, frame, sizeof(frame)) < 0) {
            perror("write /dev/dot-matrix");
            return -1;
        }
        memcpy(d->shown_frame, frame, sizeof(frame));
    }
    d->rendered = true;
    return 0;
}
