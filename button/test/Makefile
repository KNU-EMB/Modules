CC = $(CROSS_COMPILE)gcc
CFLAGS ?= -Wall -Wextra -O2
LDFLAGS ?= -static

.PHONY: all clean
all: button

button: button.o
	$(CC) $(LDFLAGS) -o $@ $^

button.o: button.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

clean:
	rm -f button.o button
