CC := $(CROSS_COMPILE)gcc
LD := $(CROSS_COMPILE)ld
KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(CURDIR)

obj-m += elev_dot.o

all:
	make -C $(KDIR) M=$(PWD) modules

clean:
	make -C $(KDIR) M=$(PWD) clean
