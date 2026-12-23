#!/bin/sh
# Boots the images in the directory of this script.
# Usage: start-qemu.sh [extra QEMU options]
#
# Quit QEMU with Ctrl-A X. OP-TEE's own console (the secure UART) goes to
# optee.log in the images directory.
set -e

IMAGES="$(cd "$(dirname "$0")" && pwd)"

# Prefer the QEMU built by Buildroot over the one of the distribution.
QEMU="${IMAGES}/../host/bin/qemu-system-aarch64"
[ -x "${QEMU}" ] || QEMU=qemu-system-aarch64

if [ -e "${IMAGES}/qemu_fw.bios" ]; then
	# TF-A BL1 + FIP (BL2, BL31, OP-TEE, U-Boot). Needs the secure world.
	MACHINE="virt,secure=on"
	BIOS="${IMAGES}/qemu_fw.bios"
else
	MACHINE="virt"
	BIOS="${IMAGES}/u-boot.bin"
fi

# TF-A and OP-TEE support up to 4 CPUs in this configuration. U-Boot is loaded
# at 0x60000000 by TF-A, so more than 512 MiB of RAM are needed. The signed FIT
# variant describes exactly 4 CPUs and 1 GiB in its device tree.
exec "${QEMU}" \
	-M "${MACHINE}" -cpu cortex-a53 -smp 4 -m 1024 \
	-nographic -serial mon:stdio -serial "file:${IMAGES}/optee.log" \
	-bios "${BIOS}" \
	-drive "file=${IMAGES}/disk.img,if=none,format=raw,id=hd0" \
	-device virtio-blk-pci,drive=hd0 \
	-netdev user,id=eth0 -device virtio-net-pci,netdev=eth0 \
	-device virtio-rng-pci \
	"$@"
