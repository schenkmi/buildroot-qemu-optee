# Builds the TA and the Linux program with the Buildroot SDK:
#   make [SDK=/path/to/sdk]
# Results are in out/deploy.

TA_UUID := d0f9dd8e-58ed-41d2-87f3-68a8b96e5f09

# Unpacked Buildroot SDK, see README.md.
SDK ?= $(HOME)/sdk

ifeq ($(filter clean,$(MAKECMDGOALS)),)
ifeq ($(wildcard $(SDK)/*/sysroot/lib/optee/export-ta_arm64/mk/ta_dev_kit.mk),)
$(error No Buildroot SDK in $(SDK), see README.md or set SDK=...)
endif
endif

SDK_DIR := $(abspath $(SDK))
CROSS := $(SDK_DIR)/bin/aarch64-linux-
SYSROOT := $(firstword $(wildcard $(SDK_DIR)/*/sysroot))
TA_DEV_KIT_DIR := $(SYSROOT)/lib/optee/export-ta_arm64
OUT := $(CURDIR)/out

.PHONY: all ta disk clean
all: $(OUT)/deploy/optee-dsa-sign ta

$(OUT)/deploy/optee-dsa-sign: host/main.c $(wildcard ta/include/*.h)
	mkdir -p $(@D)
	$(CROSS)gcc -O2 -Wall -Wextra -Ita/include -o $@ $< -lteec

# The Python of the SDK has the modules needed to sign the TA.
ta:
	mkdir -p $(OUT)/deploy
	$(MAKE) -C ta O=$(OUT)/ta CROSS_COMPILE=$(CROSS) \
		TA_DEV_KIT_DIR=$(TA_DEV_KIT_DIR) PYTHON3=$(SDK_DIR)/bin/python3
	cp $(OUT)/ta/$(TA_UUID).ta $(OUT)/deploy/

# A raw disk that holds a tar archive, to get the files into and out of QEMU.
disk: all
	tar -C $(OUT)/deploy -cf $(OUT)/transfer.img .
	truncate -s 4M $(OUT)/transfer.img

clean:
	rm -rf $(OUT)
