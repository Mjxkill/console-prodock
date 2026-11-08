JOBS ?= 4
CONSOLE_DOWNLOADS ?= $(abspath ../downloads)
ARCHIVE := $(CONSOLE_DOWNLOADS)/u-boot-2025.10.tar.bz2
BUILD := $(CURDIR)/../build/uboot
SRC := $(BUILD)/src
OUT := $(BUILD)/out
TC := $(abspath ../build/riscv32-ilp32d--musl--stable-2025.08-1/bin/riscv32-buildroot-linux-musl-)
SOURCE_DATE_EPOCH := 1791417600
export SOURCE_DATE_EPOCH
all: prepare
	$(MAKE) -C $(SRC) O=$(OUT) CROSS_COMPILE=$(TC) prodock_console_defconfig
	python3 ../tests/test_uboot_config.py --config $(OUT)/.config
	$(MAKE) -C $(SRC) O=$(OUT) CROSS_COMPILE=$(TC) -j$(JOBS)
prepare:
	python3 prepare.py $(ARCHIVE) $(SRC)
.PHONY: all prepare
