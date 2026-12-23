#!/bin/bash
# Builds and signs ${BINARIES_DIR}/fitImage. Runs before genimage.sh.
# QEMU_FIT_KEY_DIR is exported by external.mk.

set -e -o pipefail

BOARD_DIR="$(dirname "$0")"
WORK="${BUILD_DIR}/fit"

die() {
	echo "fit-image.sh: $*" >&2
	exit 1
}

# Never leave an older fitImage behind if anything below fails.
rm -f "${BINARIES_DIR}/fitImage"

[ -f "${QEMU_FIT_KEY_DIR}/fit.key" ] || die "no private key ${QEMU_FIT_KEY_DIR}/fit.key"
[ -f "${BINARIES_DIR}/u-boot-pubkey.dtb" ] || die "U-Boot was built without the key, run: make uboot-rebuild"

# A U-Boot that changed (new key) must also be the one packed into the FIP,
# where BL33 is the last image.
tail -c "$(stat -c %s "${BINARIES_DIR}/u-boot.bin")" "${BINARIES_DIR}/qemu_fw.bios" |
	cmp -s - "${BINARIES_DIR}/u-boot.bin" ||
	die "qemu_fw.bios holds an older U-Boot, run: make arm-trusted-firmware-dirclean all"

rm -rf "${WORK}"
mkdir -p "${WORK}"

dtc -q -I dts -O dtb -o "${WORK}/kernel.dtb" "${BOARD_DIR}/qemu-virt-optee.dts"
gzip -9 -n -c "${BINARIES_DIR}/Image" > "${WORK}/Image.gz"
cp "${BOARD_DIR}/image.its" "${WORK}/image.its"

"${HOST_DIR}/bin/mkimage" -f "${WORK}/image.its" -k "${QEMU_FIT_KEY_DIR}" \
	"${WORK}/fitImage" > "${WORK}/mkimage.log" || die "signing failed, see ${WORK}/mkimage.log"

# Check the signature against the very key U-Boot carries.
"${HOST_DIR}/bin/fit_check_sign" -f "${WORK}/fitImage" \
	-k "${BINARIES_DIR}/u-boot-pubkey.dtb" > "${WORK}/check.log" 2>&1 ||
	die "signature does not match U-Boot's public key, see ${WORK}/check.log"

cp "${WORK}/fitImage" "${BINARIES_DIR}/fitImage"
