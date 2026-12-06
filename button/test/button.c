#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <time.h>

#define DEVICE_NAME "/dev/button"
#define FIFO_SIZE 32

static const char *names[] = {
    "Unknown", "IN: Floor 1", "IN: Floor 2", "IN: Door Open",
    "IN: Door Close", "OUT1: Up", "OUT2: Down"
};

static void print_event(unsigned char event) {
    printf("[RX] Event %u - %s\n", (unsigned int)event,
           event <= 6 ? names[event] : names[0]);
}

static int button_test(int fd) {
    char input[64], *end;
    long choice;
    unsigned char event, received;
    int i;

    printf("Button Test Mode\n");
    for (i = 1; i <= 6; i++)
        printf("%d: %s\n", i, names[i]);
    printf("0: Exit\n\n");

    while (1) {
        printf("Select: ");
        fflush(stdout);
        if (!fgets(input, sizeof(input), stdin))
            break;

        errno = 0;
        choice = strtol(input, &end, 10);
        if (end == input || errno || (*end != '\n' && *end != '\0') ||
            choice < 0 || choice > 6) {
            printf("Enter a number from 0 to 6.\n");
            continue;
        }
        if (choice == 0)
            break;

        event = (unsigned char)choice;
        if (write(fd, &event, 1) != 1) {
            perror("write");
            return 1;
        }
        printf("[TX] Event %u\n", (unsigned int)event);

        if (read(fd, &received, 1) != 1) {
            perror("read");
            return 1;
        }
        print_event(received);
        if (received != event) {
            fprintf(stderr, "Event mismatch. Use an empty FIFO and no other readers.\n");
            return 1;
        }
    }
    return 0;
}

static int button_listen(int fd) {
    unsigned char event;
    ssize_t ret;

    printf("Waiting for physical button events...\n");
    while ((ret = read(fd, &event, 1)) == 1) {
        print_event(event);
        fflush(stdout);
    }
    if (ret < 0)
        perror("read");
    return ret < 0 ? 1 : 0;
}

/* Separate blocking reader: verify that an injected event wakes it. */
static int check_blocking(int fd) {
    int ready[2], status;
    pid_t pid;
    unsigned char event = 3, signal_byte;
    struct timespec delay = { .tv_sec = 0, .tv_nsec = 100000000 };

    if (pipe(ready) < 0)
        return 1;
    pid = fork();
    if (pid < 0) {
        close(ready[0]);
        close(ready[1]);
        return 1;
    }
    if (pid == 0) {
        int reader = open(DEVICE_NAME, O_RDONLY);
        unsigned char received;
        close(ready[0]);
        close(fd);
        if (reader < 0 || write(ready[1], &event, 1) != 1)
            _exit(1);
        close(ready[1]);
        if (read(reader, &received, 1) != 1 || received != event)
            _exit(1);
        close(reader);
        _exit(0);
    }
    close(ready[1]);
    if (read(ready[0], &signal_byte, 1) != 1) {
        close(ready[0]);
        waitpid(pid, NULL, 0);
        return 1;
    }
    close(ready[0]);
    nanosleep(&delay, NULL);
    if (waitpid(pid, &status, WNOHANG) != 0)
        return 1;
    if (write(fd, &event, 1) != 1) {
        kill(pid, SIGTERM);
        waitpid(pid, NULL, 0);
        return 1;
    }
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
        return 1;
    return 0;
}

static int button_check(int fd) {
    unsigned char event, invalid[] = { 1, 2 };
    int i;

    if (read(fd, &event, 1) != -1 || errno != EAGAIN)
        goto fail_empty;
    puts("[PASS] Empty FIFO: EAGAIN");

    event = 0;
    if (write(fd, &event, 1) != -1 || errno != EINVAL)
        goto fail_invalid;
    event = 7;
    if (write(fd, &event, 1) != -1 || errno != EINVAL)
        goto fail_invalid;
    if (write(fd, invalid, sizeof(invalid)) != -1 || errno != EINVAL)
        goto fail_invalid;
    puts("[PASS] Invalid event and length: EINVAL");

    for (i = 0; i < FIFO_SIZE; i++) {
        event = (unsigned char)(i % 6 + 1);
        if (write(fd, &event, 1) != 1)
            goto fail_fifo;
    }
    event = 1;
    if (write(fd, &event, 1) != -1 || errno != ENOSPC)
        goto fail_fifo;
    puts("[PASS] FIFO full: ENOSPC");

    for (i = 0; i < FIFO_SIZE; i++) {
        if (read(fd, &event, 1) != 1 || event != (unsigned char)(i % 6 + 1))
            goto fail_fifo;
    }
    if (read(fd, &event, 1) != -1 || errno != EAGAIN)
        goto fail_fifo;
    puts("[PASS] All six events and FIFO order");

    if (check_blocking(fd)) {
        fprintf(stderr, "[FAIL] Blocking read wake-up\n");
        return 1;
    }
    puts("[PASS] Blocking read wake-up");
    return 0;

fail_empty:
    fprintf(stderr, "[FAIL] Empty FIFO (start with a fresh module)\n");
    return 1;
fail_invalid:
    fprintf(stderr, "[FAIL] Invalid input handling\n");
    return 1;
fail_fifo:
    fprintf(stderr, "[FAIL] FIFO capacity or ordering\n");
    return 1;
}

int main(int argc, char **argv) {
    int fd, ret, listen = 0, check = 0;

    if (argc == 2 && !strcmp(argv[1], "--listen"))
        listen = 1;
    else if (argc == 2 && !strcmp(argv[1], "--check"))
        check = 1;
    else if (argc != 1) {
        fprintf(stderr, "Usage: %s [--listen | --check]\n", argv[0]);
        return 1;
    }

    fd = open(DEVICE_NAME, listen ? O_RDONLY : O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        perror("open");
        return 1;
    }

    if (listen)
        ret = button_listen(fd);
    else if (check)
        ret = button_check(fd);
    else
        ret = button_test(fd);

    close(fd);
    return ret;
}
