#define _POSIX_C_SOURCE 200809L
#include "application.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stopping;

static void stop_signal(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int monotonic_ms(uint64_t *now)
{
    struct timespec value;

    if (clock_gettime(CLOCK_MONOTONIC, &value) < 0)
        return -1;
    *now = (uint64_t)value.tv_sec * 1000 + value.tv_nsec / 1000000;
    return 0;
}

static void usage(FILE *stream, const char *program)
{
    fprintf(stream,
        "Usage: %s [--mock] [--initial-floor 1|2]\n"
        "  --travel-ms N  Floor travel time (default 3000)\n"
        "  --door-ms N    Full door opening/closing time (default 1000)\n"
        "  --hold-ms N    Door-open hold time (default 3000)\n"
        "  --beep-ms N    Arrival beep (default 500, 0 disables)\n"
        "Times: 1..600000 ms, beep permits 0. Loop interval: 20 ms.\n"
        "Mock input: 1/2=floor, 3=open, 4=close, 5=hall1, 6=hall2, q=quit.\n"
        "Real mode uses /dev/button, /dev/buzzer, /dev/7-segment, /dev/dot-matrix.\n",
        program);
}

static int parse_number(const char *text, uint64_t *number)
{
    char *end;
    unsigned long long value;

    if (!*text || *text == '-')
        return -1;
    errno = 0;
    value = strtoull(text, &end, 10);
    if (errno || *end || value > 600000)
        return -1;
    *number = value;
    return 0;
}

int main(int argc, char **argv)
{
    struct timing timing = {3000, 1000, 3000, 500};
    struct elevator e;
    struct devices devices;
    struct sigaction action = {0};
    bool mock = false, input_closed = false;
    unsigned initial_floor = 1, last_floor = 0, last_pending = UINT_MAX;
    int last_phase = -1, input_flags = -1, result = 0;
    uint64_t now, number;

    for (int i = 1; i < argc; i++) {
        const char *option = argv[i];
        if (!strcmp(option, "--help")) {
            usage(stdout, argv[0]);
            return 0;
        }
        if (!strcmp(option, "--mock")) {
            mock = true;
            continue;
        }
        if (++i >= argc || parse_number(argv[i], &number) < 0)
            goto bad_option;
        if (!strcmp(option, "--initial-floor")) {
            if (number != 1 && number != 2)
                goto bad_option;
            initial_floor = (unsigned)number;
        } else if (!strcmp(option, "--beep-ms")) {
            timing.beep_ms = number;
        } else {
            if (!number)
                goto bad_option;
            if (!strcmp(option, "--travel-ms")) timing.travel_ms = number;
            else if (!strcmp(option, "--door-ms")) timing.door_ms = number;
            else if (!strcmp(option, "--hold-ms")) timing.hold_ms = number;
            else goto bad_option;
        }
    }

    setvbuf(stdout, NULL, _IOLBF, 0);
    action.sa_handler = stop_signal;
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGINT, &action, NULL) < 0 || sigaction(SIGTERM, &action, NULL) < 0) {
        perror("sigaction");
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    if (devices_open(&devices, mock) < 0)
        return 1;
    if (mock) {
        input_flags = fcntl(STDIN_FILENO, F_GETFL);
        if (input_flags < 0 || fcntl(STDIN_FILENO, F_SETFL, input_flags | O_NONBLOCK) < 0) {
            perror("nonblocking stdin");
            result = 1;
            goto done;
        }
        puts("MOCK: enter 1..6 then Enter; q quits. EOF completes queued trips.");
    } else {
        /* Discard up to one FIFO's worth of events from before application startup. */
        for (unsigned i = 0, event; i < 32; i++) {
            int status = devices_button(&devices, &event);
            if (status < 0) {
                perror("initial read /dev/button");
                result = 1;
                goto done;
            }
            if (!status)
                break;
        }
    }
    if (monotonic_ms(&now) < 0) {
        perror("clock_gettime");
        result = 1;
        goto done;
    }
    elevator_init(&e, &timing, initial_floor, now);

    while (!stopping) {
        if (monotonic_ms(&now) < 0) {
            perror("clock_gettime");
            result = 1;
            break;
        }
        elevator_tick(&e, now);
        for (unsigned i = 0; i < 32 && !input_closed && !stopping; i++) {
            unsigned event;
            if (mock) {
                char key;
                ssize_t count = read(STDIN_FILENO, &key, 1);
                if (!count) { input_closed = true; break; }
                if (count < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
                        break;
                    perror("read stdin"); result = 1; stopping = 1; break;
                }
                if (key == 'q' || key == 'Q') { stopping = 1; break; }
                if (key == ' ' || key == '\n' || key == '\r' || key == '\t')
                    continue;
                if (key < '1' || key > '6') {
                    fprintf(stderr, "Ignored input: use 1..6 or q.\n");
                    continue;
                }
                event = (unsigned)(key - '0');
            } else {
                int status = devices_button(&devices, &event);
                if (status < 0) {
                    perror("read /dev/button"); result = 1; stopping = 1; break;
                }
                if (!status)
                    break;
            }
            if (event < 1 || event > 6) {
                fprintf(stderr, "Ignored invalid button event: %u\n", event);
                continue;
            }
            printf("BUTTON event=%u\n", event);
            elevator_button(&e, event, now);
        }
        if (stopping)
            break;
        if (last_phase != (int)e.phase || last_floor != e.floor || last_pending != e.pending) {
            printf("STATE floor=%u target=%u phase=%s pending=0x%x\n",
                   e.floor, e.target, elevator_phase_name(e.phase), e.pending);
            last_phase = e.phase;
            last_floor = e.floor;
            last_pending = e.pending;
        }
        if (devices_render(&devices, &e, now) < 0) {
            result = 1;
            break;
        }
        if (input_closed && e.phase == IDLE && !e.pending && !e.buzzer)
            break;
        struct timespec interval = {0, 20 * 1000 * 1000};
        if (nanosleep(&interval, NULL) < 0 && errno != EINTR) {
            perror("nanosleep");
            result = 1;
            break;
        }
    }

done:
    if (input_flags >= 0 && fcntl(STDIN_FILENO, F_SETFL, input_flags) < 0) {
        perror("restore stdin flags");
        result = 1;
    }
    if (devices_close(&devices) < 0)
        result = 1;
    return result;

bad_option:
    usage(stderr, argv[0]);
    return 2;
}
