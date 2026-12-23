# U-Boot boot script (compiled to boot.scr by mkimage), used with and without
# TF-A + OP-TEE.
#
# The device tree is the one U-Boot itself runs on: QEMU generates it, and in
# the OP-TEE variant TF-A adds PSCI and OP-TEE adds its own nodes and memory
# reservations. No patching is needed.

setenv bootargs "console=ttyAMA0 earlycon root=PARTUUID=51454d55-02 rootfstype=ext4 rootwait"

# Not U-Boot's default ${kernel_addr_r} (0x40400000): a kernel there can reach
# OP-TEE's shared memory at 0x42000000 (2 MiB).
setenv kernel_addr_r 0x44000000

load virtio 0:2 ${kernel_addr_r} boot/Image

booti ${kernel_addr_r} - ${fdtcontroladdr}
