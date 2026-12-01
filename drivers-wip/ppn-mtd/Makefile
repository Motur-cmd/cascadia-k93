# Out-of-tree build against the k93 kernel (workhorse):
#   make KDIR=~/k93/linux-sdhci
KDIR ?= $(HOME)/k93/linux-sdhci
CROSS = ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- CC=arm-linux-gnueabihf-gcc-13
all:
	$(MAKE) -C $(KDIR) $(CROSS) M=$(CURDIR) modules
clean:
	$(MAKE) -C $(KDIR) $(CROSS) M=$(CURDIR) clean
