CC := $(CROSS_COMPILE)gcc

CFLAGS = -Wall -I../driver
LDFLAGS = -static

all: dottest

dottest: dottest.c ../driver/elev_dot.h
	$(CC) $(CFLAGS) -o dottest dottest.c $(LDFLAGS)

clean:
	rm -f dottest
