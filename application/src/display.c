#include "application.h"
#include <string.h>

void elevator_frame(const struct elevator *e, uint64_t now, uint8_t frame[24])
{
    static const uint8_t up[8] = {0x18,0x3c,0x7e,0xdb,0x18,0x18,0x18,0x00};
    static const uint8_t down[8] = {0x18,0x18,0x18,0xdb,0x7e,0x3c,0x18,0x00};
    static const uint8_t door_columns[4] = {0x99,0xa5,0xc3,0x81};
    unsigned position, row;

    if (e->phase == MOVING_UP) {
        memcpy(frame, up, 8);
    } else if (e->phase == MOVING_DOWN) {
        memcpy(frame, down, 8);
    } else {
        position = elevator_door_position(e, now) * 3 / 1000;
        frame[0] = frame[7] = 0xff;
        for (row = 1; row < 7; row++)
            frame[row] = door_columns[position];
    }
    for (unsigned floor = 1; floor <= 2; floor++) {
        uint8_t *hall = frame + floor * 8;
        if (e->phase == MOVING_UP || e->phase == MOVING_DOWN || e->floor == floor) {
            memcpy(hall, frame, 8);
        } else {
            memset(hall, 0, 8);
            hall[0] = hall[7] = 0xff;
            for (row = 1; row < 7; row++)
                hall[row] = 0x99;
        }
    }
}
