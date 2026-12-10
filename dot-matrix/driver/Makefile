CC := $(CROSS_COMPILE)gcc
LD := $(CROSS_COMPILE)ld
KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(CURDIR)

obj-m += dot-matrix.o

all:
	make -C $(KDIR) M=$(PWD) modules

clean:
	make -C $(KDIR) M=$(PWD) clean
