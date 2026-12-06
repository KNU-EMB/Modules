CC := $(CROSS_COMPILE)gcc
LD := $(CROSS_COMPILE)ld
# 직접 빌드한 커널(~/linux)로 부팅했으므로 /lib/modules/.../build 가 ~/linux 를 가리킴
KDIR ?= /lib/modules/$(shell uname -r)/build
PWD := $(CURDIR)

obj-m += elev_dot.o

all:
	make -C $(KDIR) M=$(PWD) modules

clean:
	make -C $(KDIR) M=$(PWD) clean
