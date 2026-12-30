# optee-dsa-sign

Example trusted application (TA) for OP-TEE. Linux calculates a SHA-256 hash and
the TA signs it. The private key is created in the TA and never leaves it.

This directory belongs into the root of `buildroot-qemu-optee`. All commands
start here:

```sh
cd /work/buildroot-qemu-optee/optee-dsa-sign
```

| Path | Content |
|---|---|
| `ta/dsa_sign_ta.c` | The TA: create key, read public key, sign |
| `ta/include/dsa_sign_ta.h` | Interface between the two sides |
| `ta/include/dsa_params.h` | DSA domain parameters p, q, g (public) |
| `host/main.c` | Linux program, writes DER files for OpenSSL |

It supports DSA (2048-bit p, 256-bit q) and ECDSA (P-256). For something new,
use ECDSA: FIPS 186-5 no longer approves DSA for creating signatures.

## Create the SDK

Once, and again after a change of OP-TEE:

```sh
cd /path/to/buildroot-qemu-optee
v=optee    # uboot, optee or optee_fit

make -C buildroot O=$PWD/buildroot-output-qemu-$v sdk
mkdir -p ~/sdk
tar -C ~/sdk --strip-components=1 -xzf \
    buildroot-output-qemu-$v/images/aarch64-buildroot-linux-gnu_sdk-buildroot.tar.gz
~/sdk/relocate-sdk.sh
```

The SDK holds the compiler, `libteec`, the TA development kit
(`<sysroot>/lib/optee/export-ta_arm64`) and the Python that signs the TA.

## Build

```sh
cd examples/optee-dsa-sign
make disk
```

For an SDK in another place than `~/sdk`: `make SDK=/path/to/sdk disk`.

`out/deploy` then holds the program and the TA. `out/transfer.img` holds the same
files as a tar archive, for QEMU.

## Run in QEMU

```sh
../../buildroot-output-qemu-$v/images/start-qemu.sh \
    -drive file=$PWD/out/transfer.img,if=none,format=raw,id=app -device virtio-blk-pci,drive=app
```

In QEMU, as `root`:

```sh
mkdir -p /tmp/app /tmp/result
tar xf /dev/vdb -C /tmp/app
mkdir -p /lib/optee_armtz
cp /tmp/app/*.ta /lib/optee_armtz/
cp /tmp/app/optee-dsa-sign /usr/bin/

cd /tmp/result
echo "hello" > msg
H=$(sha256sum msg | cut -d' ' -f1)

optee-dsa-sign dsa keygen          # once, the key survives a reboot
optee-dsa-sign dsa pubkey pub.der
optee-dsa-sign dsa sign $H sig.der

tar cf /dev/vdb -C /tmp/result . && sync
poweroff
```

## Verify on the PC

```sh
mkdir -p out/result && tar xf out/transfer.img -C out/result && cd out/result
openssl dgst -sha256 -verify pub.der -keyform DER -signature sig.der msg
```

It must print `Verified OK`. Use `ecdsa` instead of `dsa` for ECDSA.

## Before you use this in a product

- **Who may sign:** the TA signs any hash for any program that can open
  `/dev/tee0`. It cannot know what the hash stands for. Restrict the access to
  the device or check the caller in `TA_OpenSessionEntryPoint()`.
- **TA signing key:** the development kit signs the TA with OP-TEE's published
  test key, so anybody can build a TA that your system accepts. Set
  `TA_SIGN_KEY` to your own key, for OP-TEE and for the TA.
- **Secure storage:** the keys are encrypted files in the root file system,
  derived from a hardware key. QEMU has no secret one, so there it is only a
  test.
