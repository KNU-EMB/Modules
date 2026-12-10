#ifndef APPLICATION_H
#define APPLICATION_H

#include <stdbool.h>
#include <stdint.h>

enum phase { IDLE, MOVING_UP, MOVING_DOWN, DOOR_OPENING, DOOR_OPEN, DOOR_CLOSING };

struct timing {
    uint64_t travel_ms, door_ms, hold_ms, beep_ms;
};

struct elevator {
    struct timing timing;
    enum phase phase;
    unsigned floor, target, pending;
    bool buzzer;
    uint64_t started_at, deadline, buzzer_until;
    unsigned door_from; /* 0 = closed, 1000 = fully open */
};

void elevator_init(struct elevator *e, const struct timing *timing,
                   unsigned initial_floor, uint64_t now);
void elevator_button(struct elevator *e, unsigned event, uint64_t now);
void elevator_tick(struct elevator *e, uint64_t now);
unsigned elevator_door_position(const struct elevator *e, uint64_t now);
void elevator_frame(const struct elevator *e, uint64_t now, uint8_t frame[24]);
const char *elevator_phase_name(enum phase phase);

struct devices {
    int button, buzzer, segment, dot;
    bool mock, rendered, button_locked;
    unsigned shown_floor;
    bool shown_buzzer;
    uint8_t shown_frame[24];
};

int devices_open(struct devices *d, bool mock);
int devices_button(struct devices *d, unsigned *event);
int devices_render(struct devices *d, const struct elevator *e, uint64_t now);
int devices_close(struct devices *d);

#endif
