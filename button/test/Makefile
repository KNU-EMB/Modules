CC := $(CROSS_COMPILE)gcc

CFLAGS =
LDFLAGS = -static

all: button

button: button.o
	$(CC) $(LDFLAGS) -o button button.o

button.o: button.c
	$(CC) $(CDFLAGS) -o button.o -c button.c

clean:
	rm -f button.o button