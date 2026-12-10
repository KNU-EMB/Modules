#include "application.h"
#include <string.h>

static unsigned floor_bit(unsigned floor)
{
    return 1U << (floor - 1);
}

unsigned elevator_door_position(const struct elevator *e, uint64_t now)
{
    unsigned target;
    uint64_t progress, duration;

    if (e->phase == DOOR_OPEN)
        return 1000;
    if (e->phase != DOOR_OPENING && e->phase != DOOR_CLOSING)
        return 0;
    target = e->phase == DOOR_OPENING ? 1000 : 0;
    if (now >= e->deadline)
        return target;
    duration = e->deadline - e->started_at;
    progress = now > e->started_at ? now - e->started_at : 0;
    if (target > e->door_from)
        return e->door_from + (target - e->door_from) * progress / duration;
    return e->door_from - (e->door_from - target) * progress / duration;
}

static void door_start(struct elevator *e, bool opening, uint64_t now)
{
    unsigned from = elevator_door_position(e, now);
    unsigned distance = opening ? 1000 - from : from;

    e->door_from = from;
    e->started_at = now;
    if (!distance) {
        e->phase = opening ? DOOR_OPEN : IDLE;
        e->deadline = now + (opening ? e->timing.hold_ms : 0);
        return;
    }
    e->phase = opening ? DOOR_OPENING : DOOR_CLOSING;
    /* A reversal continues from the current position instead of jumping. */
    e->deadline = now + (e->timing.door_ms * distance + 999) / 1000;
}

static void serve_current_floor(struct elevator *e, uint64_t now)
{
    e->pending &= ~floor_bit(e->floor);
    if (e->phase == DOOR_OPEN)
        e->deadline = now + e->timing.hold_ms;
    else if (e->phase != DOOR_OPENING)
        door_start(e, true, now);
}

static void dispatch(struct elevator *e, uint64_t now)
{
    unsigned other = 3 - e->floor;

    if (e->phase != IDLE)
        return;
    if (e->pending & floor_bit(e->floor)) {
        serve_current_floor(e, now);
    } else if (e->pending & floor_bit(other)) {
        e->target = other;
        e->phase = other > e->floor ? MOVING_UP : MOVING_DOWN;
        e->started_at = now;
        e->deadline = now + e->timing.travel_ms;
    }
}

void elevator_init(struct elevator *e, const struct timing *timing,
                   unsigned initial_floor, uint64_t now)
{
    memset(e, 0, sizeof(*e));
    e->timing = *timing;
    e->phase = IDLE;
    e->floor = initial_floor;
    e->target = initial_floor;
    e->started_at = now;
}

void elevator_button(struct elevator *e, unsigned event, uint64_t now)
{
    unsigned requested = 0;
    bool moving = e->phase == MOVING_UP || e->phase == MOVING_DOWN;

    switch (event) {
    case 1: case 5: requested = 1; break;
    case 2: case 6: requested = 2; break;
    case 3:
        if (!moving)
            serve_current_floor(e, now);
        return;
    case 4:
        if (e->phase == DOOR_OPEN || e->phase == DOOR_OPENING) {
            door_start(e, false, now);
            dispatch(e, now);
        }
        return;
    default:
        return;
    }
    e->pending |= floor_bit(requested);
    if (!moving && requested == e->floor)
        serve_current_floor(e, now);
    dispatch(e, now);
}

void elevator_tick(struct elevator *e, uint64_t now)
{
    if (e->buzzer && now >= e->buzzer_until)
        e->buzzer = false;
    if (e->phase == IDLE) {
        dispatch(e, now);
        return;
    }
    if (now < e->deadline)
        return;

    switch (e->phase) {
    case MOVING_UP: case MOVING_DOWN:
        e->floor = e->target;
        e->pending &= ~floor_bit(e->floor);
        e->buzzer = e->timing.beep_ms != 0;
        e->buzzer_until = now + e->timing.beep_ms;
        door_start(e, true, now);
        break;
    case DOOR_OPENING:
        e->phase = DOOR_OPEN;
        e->deadline = now + e->timing.hold_ms;
        break;
    case DOOR_OPEN:
        door_start(e, false, now);
        break;
    case DOOR_CLOSING:
        e->phase = IDLE;
        dispatch(e, now);
        break;
    case IDLE:
        break;
    }
}

const char *elevator_phase_name(enum phase phase)
{
    switch (phase) {
    case IDLE: return "IDLE";
    case MOVING_UP: return "MOVING_UP";
    case MOVING_DOWN: return "MOVING_DOWN";
    case DOOR_OPENING: return "DOOR_OPENING";
    case DOOR_OPEN: return "DOOR_OPEN";
    case DOOR_CLOSING: return "DOOR_CLOSING";
    }
    return "UNKNOWN";
}
