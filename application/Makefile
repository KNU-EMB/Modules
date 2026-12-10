ifneq ($(strip $(CROSS_COMPILE)),)
CC := $(CROSS_COMPILE)gcc
endif
CPPFLAGS += -I.
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Werror
SOURCES := main.c src/elevator.c src/display.c src/devices.c
OBJECTS := $(SOURCES:.c=.o)
DEPS := $(OBJECTS:.o=.d)

.PHONY: all clean
all: elevator

elevator: $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $(OBJECTS) $(LDLIBS)

%.o: %.c application.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

-include $(DEPS)

clean:
	rm -f elevator $(OBJECTS) $(DEPS)
