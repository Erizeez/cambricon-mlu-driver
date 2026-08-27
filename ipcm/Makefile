
$(warning "BOARD_NAME: "$(BOARD_NAME))
ifneq (,$(filter $(BOARD_NAME), c30s c50 c50s))
KERN_DIR ?=
PWD :=$(shell pwd)


MOD_DIR = $(PWD)
TEST_DIR = $(PWD)/test/userspace/
DAEMON_DIR = $(PWD)/daemon/

ifneq (,$(filter $(BOARD_NAME), xxx))
KBUILD_PARAMS ?=
KBUILD_PARAMS += ARCH=arm64
KBUILD_PARAMS += CROSS_COMPILE=aarch64-linux- #gcc9.3
KBUILD_PARAMS += PRE_COMPILE_CC=aarch64-linux-gcc
else
KBUILD_PARAMS ?=
KBUILD_PARAMS += ARCH=arm64
KBUILD_PARAMS += CROSS_COMPILE=aarch64-linux-gnu-
KBUILD_PARAMS += PRE_COMPILE_CC=aarch64-linux-gnu-gcc
endif

all:
	$(OPTION) $(MAKE) $(FLAG) $(KBUILD_PARAMS) -C $(KERN_DIR) M=$(PWD) modules
	$(STRIP) -S ipcm_drv.ko
	cd $(DAEMON_DIR) && $(MAKE) && cd $(TEST_DIR) && $(MAKE) && cd $(MOD_DIR)

clean:
	$(MAKE) $(KBUILD_PARAMS) -C $(KERN_DIR) M=$(PWD) clean
	cd $(DAEMON_DIR) && $(MAKE) clean && cd $(TEST_DIR) && $(MAKE) clean && cd $(MOD_DIR)

else
all:
	@echo "skip build ipcm drv/lib/bin"
clean:
	@echo "skip build ipcm drv/lib/bin"
endif
