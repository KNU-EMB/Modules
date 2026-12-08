CC := $(CROSS_COMPILE)gcc

CFLAGS = -Wall -Wextra -O2 -I../../dot-matrix/driver
LDFLAGS = -static

all: full_test

full_test: full_test.c ../../dot-matrix/driver/elev_dot.h
	$(CC) $(CFLAGS) -o full_test full_test.c $(LDFLAGS)

clean:
	rm -f full_test
