#!/bin/sh
# Puts start-qemu.sh next to the images. disk.img is made by Buildroot's
# support/scripts/genimage.sh, which runs after this script.
set -e
install -m 0755 "$(dirname "$0")/start-qemu.sh" "${BINARIES_DIR}/start-qemu.sh"
