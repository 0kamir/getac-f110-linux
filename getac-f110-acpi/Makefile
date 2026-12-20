obj-m := getac_f110.o

KVER ?= $(shell uname -r)
KDIR ?= /lib/modules/$(KVER)/build
PWD  := $(shell pwd)

# Auto-detect Clang-built kernels (e.g. CachyOS)
ifeq ($(shell grep -q '^CONFIG_CC_IS_CLANG=y' $(KDIR)/.config 2>/dev/null && echo y),y)
  LLVM_ARG := LLVM=1
else
  LLVM_ARG :=
endif

.PHONY: all clean

all:
	$(MAKE) -C $(KDIR) M=$(PWD) $(LLVM_ARG) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) $(LLVM_ARG) clean
