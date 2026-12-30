# buildroot-qemu-optee: QEMU aarch64 with TF-A, OP-TEE, U-Boot and Linux 7.x

Buildroot br2-external tree (`QEMU_OPTEE`) for the QEMU aarch64 `virt` machine.

| Defconfig | Boot chain |
|---|---|
| `qemu_aarch64_uboot_defconfig` | U-Boot, Linux |
| `qemu_aarch64_optee_defconfig` | TF-A, OP-TEE, U-Boot, Linux |
| `qemu_aarch64_optee_fit_defconfig` | same, kernel and device tree in a signed FIT image |

| Component | Version / source |
|---|---|
| Buildroot | 2026.11, unmodified, git submodule |
| Toolchain | Bootlin pre-built aarch64 glibc, stable |
| Linux | 7.3.x (`BR2_LINUX_KERNEL_LATEST_VERSION`), Buildroot's small `board/qemu/aarch64-virt/linux.config` |
| U-Boot | 2026.10, `qemu_arm64` |
| TF-A | v2.12, platform `qemu` |
| OP-TEE | 4.9.0, platform `vexpress-qemu_armv8a` |

After cloning, fetch Buildroot with `git submodule update --init`. For a native
build, install Buildroot's host dependencies (see `buildroot/README.md`); the
Docker image below already includes them.

## Build and run

```sh
cd /path/to/buildroot-qemu-optee
v=optee    # uboot, optee or optee_fit

# optee_fit only, once: create the signing key in ./keys
buildroot-external/board/qemu-aarch64-optee-fit/gen-key.sh keys

make -C buildroot O=$PWD/buildroot-output-qemu-$v \
     BR2_EXTERNAL=$PWD/buildroot-external qemu_aarch64_${v}_defconfig
make -C buildroot O=$PWD/buildroot-output-qemu-$v

buildroot-output-qemu-$v/images/start-qemu.sh
```

Log in as `root` (no password). **Quit QEMU with Ctrl-A X.** Extra QEMU options can be added to
the command, e.g. `start-qemu.sh -s -S` to wait for gdb.

The build includes QEMU itself. To use the one of your distribution instead,
remove `BR2_PACKAGE_HOST_QEMU` and `BR2_PACKAGE_HOST_QEMU_SYSTEM_MODE` from the defconfig.

## Build SDK

```sh
cd /path/to/buildroot-qemu-optee
v=optee    # uboot, optee or optee_fit

make -C buildroot O=$PWD/buildroot-output-qemu-$v sdk
```

## Consoles

| UART | Output |
|---|---|
| Normal, `0x09000000` | Terminal: TF-A, U-Boot, Linux (`ttyAMA0`) |
| Secure, `0x09040000` | `images/optee.log`: OP-TEE and trusted applications |

## Verify

The `nproc` check applies to all variants; the PSCI, OP-TEE and `xtest` checks
are for `optee` and `optee_fit` only.

```sh
nproc                      # 4
dmesg | grep -i psci       # PSCIv1.1 detected in firmware
dmesg | grep -i optee      # initialized driver
ls /dev/tee*               # /dev/tee0 /dev/teepriv0
xtest                      # OP-TEE test suite, slow under emulation
```

## How it boots

- **Firmware:** `qemu_fw.bios` (TF-A BL1 + FIP with BL2, BL31, OP-TEE and
  U-Boot) is mapped as flash at address 0. Without TF-A it is `u-boot.bin`.
- **Device tree:** QEMU generates it, TF-A adds PSCI and OP-TEE adds its nodes.
- **Kernel:** `boot.scr` on the FAT partition of `disk.img` loads `/boot/Image`
  from the root file system.
- **Secure memory:** with `secure=on`, QEMU keeps the normal world out of the
  RAM at `0x0e000000`.

### Memory map

| Address | Content |
|---|---|
| `0x00000000` | Flash: `qemu_fw.bios`, or `u-boot.bin` without TF-A |
| `0x0e000000` (1 MiB) | TF-A, secure RAM |
| `0x0e100000` (15 MiB) | OP-TEE, secure RAM |
| `0x40000000` | Start of RAM, device tree from QEMU |
| `0x42000000` (2 MiB) | OP-TEE static shared memory |
| `0x44000000` | Kernel |
| `0x50000000` | `fitImage` while loading |
| `0x60000000` | U-Boot, loaded by TF-A |

The kernel is not loaded at U-Boot's default `0x40400000`, because from there it
could reach into OP-TEE's shared memory.

## Signed FIT variant

1. After the U-Boot build, `external.mk` adds the public key to U-Boot's device
   tree, marked `required = "conf"`. TF-A packs that U-Boot into the FIP.
2. `fit-image.sh` signs kernel and device tree into `fitImage` and checks the
   result against U-Boot's key.
3. U-Boot runs a fixed boot command: load `fitImage` and `bootm` it. On failure
   it resets. It ignores `boot.scr` and any stored environment, and gives no
   shell.

Nobody can sign a device tree that QEMU generates at run time. So
`board/qemu-aarch64-optee-fit/qemu-virt-optee.dts` describes the machine. U-Boot
carries it together with the public key, and Linux gets it from the FIT image.
U-Boot needs the patch in `uboot-patches/` for that.

See `fit-signing.md` for a fuller explanation of the trust anchor and what
signing does and does not protect.

**It is fixed to 4 CPUs, 1 GiB RAM and PCI virtio devices.** If you change
`-smp` or `-m`, or OP-TEE's `CFG_SHMEM_*` or
`CFG_CORE_ASYNC_NOTIF_GIC_INTID`, change the `.dts` too.

| Changed | Run |
|---|---|
| Kernel | `make linux-rebuild all` |
| `.dts`, U-Boot settings or key | `make uboot-dirclean arm-trusted-firmware-dirclean all` |

Not protected: `qemu_fw.bios` itself and the root file system.

Negative test:

```sh
cd buildroot-output-qemu-optee_fit
rm -rf /tmp/otherkey
../buildroot-external/board/qemu-aarch64-optee-fit/gen-key.sh /tmp/otherkey
(cd build/fit && ../../host/bin/mkimage -f image.its -k /tmp/otherkey /tmp/fitImage.bad)
host/bin/mcopy -o -i images/disk.img@@512 /tmp/fitImage.bad ::fitImage
images/start-qemu.sh
```

U-Boot must report `Failed to verify required signature` and reset. `make`
restores the good image.

## Debugging

- U-Boot prompt: press a key during the countdown. The FIT variant has none on
  purpose; set `CONFIG_BOOTDELAY=3` in its `uboot-fit.fragment` temporarily and
  rebuild with `make uboot-dirclean arm-trusted-firmware-dirclean all`.
- The EFI messages before `Booting bootflow ... with script` are harmless:
  U-Boot tries EFI first, then finds `boot.scr`.

## Update Buildroot

```sh
cd buildroot && git fetch origin --tags && git checkout <version> && cd ..
git commit -m "Update Buildroot to <version>" buildroot
```

Then check that the patch in `board/qemu-aarch64-optee-fit/uboot-patches` still
applies to the new U-Boot.

## Docker

### Build the Docker image

```sh
cd /path/to/buildroot-qemu-optee
docker build -t buildroot-dev:latest .
```

Pass `--build-arg GIT_NAME=... --build-arg GIT_EMAIL=...` to set the git
identity inside the container.

h
docker volume create buildroot-output
```

### Start the development container

```sh
docker run --rm -it \
--name buildroot-dev \
-v "$(pwd):/build" \
buildroot-dev:latest
```

The repository is mounted at `/build`, so build output lands in
`buildroot-output-qemu-*` on the host and no separate volume is needed.
Run `git submodule update --init` inside the container once, if `buildroot/` is
empty.

### Start the development container with a volume for the build output
```sh
docker run --rm -it \
--name buildroot-dev \
-v "$(pwd):/build" \
-v buildroot-output:/build/output \
buildroot-dev:latest
```

### Clean up

```sh
docker rmi buildroot-dev:latest
```

`--rm` removes the container when it exits.

## Release

```sh
git tag -a V1.0.0 -m "update to buildroot 2026.11, TF v2.12, OP_TEE 4.9.0, U-Boot 2026.10 and Kernel 7.3.x with FIT signature verification"
git push --tags
```
