KERN_DIR ?=

ccflags-y += -I../../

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

PHONY +=ipcm_ipc_demo

ipcm_ipc_demo:
	$(OPTION) $(MAKE) $(TARGET_CAMBRICON_CFLAGS) $(FLAG) $(KBUILD_PARAMS) -C $(KERN_DIR) M=$(PWD) modules && $(STRIP) -S rpmsg_ipc_demo.ko

obj-m := rpmsg_ipc_demo.o

PHONY += clean
clean:
	rm -rf *.ko
	@find . -type f -name '*.o' -delete
	@find . -type f -name '*.mod' -delete
	@find . -type f -name '*.cmd' -delete
	rm -rf *.mod.c
	@rm -f Module.symvers
	@rm -f modules.order

.PHONY: $(PHONY)
