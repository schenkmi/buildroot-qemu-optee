# FIT image signing in U-Boot

After reading this guide, you can explain how a signed Flat Image Tree (FIT) proves to U-Boot that a kernel and device tree came from your build, where the trust anchor lives, and what signing does not protect. The guide follows this repository's `qemu_aarch64_optee_fit` variant, which boots a Linux kernel and device tree from one signed `fitImage`.

## The problem

A FIT is a container. It packs a kernel, a device tree, and metadata into one file that U-Boot loads and boots with `bootm`. A hash inside the FIT detects corruption, but it does not stop someone from replacing the whole file with a different kernel and a matching hash. Signing adds authentication: you sign a hash of the contents with a private key, and U-Boot checks the signature with a public key it already trusts before it boots anything.

Signing only the individual images leaves a gap. You could combine a kernel from one build with a device tree from another, and each image would still verify on its own. Signing the *configuration* — the entry that selects which kernel and device tree belong together — closes that gap. This repository signs the configuration, not just the images.

## Core idea

Three roles matter:

- **Signer.** Your build host. It holds the private key and runs `mkimage` to create and sign the FIT.
- **Trust anchor.** U-Boot, carrying the matching public key inside its own device tree. U-Boot does not fetch the key from the disk or from the FIT itself.
- **Image.** The `fitImage` file. It carries the kernel, the device tree, their hashes, and the signature over the configuration.

The flow is one-way at boot time. U-Boot already trusts its embedded public key. It loads `fitImage`, recomputes the hashes, checks the signature against the embedded key, and only then boots. If the check fails, the boot stops.

```mermaid
flowchart LR
    A[Build host: private key] --> B[mkimage -f image.its -k keydir]
    B --> C[fitImage: kernel + DT + signature]
    D[U-Boot control DT: public key, required = conf] --> E[U-Boot bootm]
    C --> E
    E --> F[Verify signature, then boot]
```

## How it works

### The trust anchor: public key in U-Boot

The public key lives in U-Boot's control device tree, under `/signature`. It is not inside the signed image, because then an attacker could replace both. The key node records the algorithm, for example `sha256,rsa2048`, and a `key-name-hint` such as `fit` so `mkimage` finds the right key in a key directory.

A key without a `required` property is not enforced. This repository marks the key `required = "conf"` when it embeds the key. That means the selected configuration must verify against the key, and the individual images are then checked through the hashes covered by the configuration signature. The alternative, `required = "image"`, requires every image to verify individually. `conf` is the mode this repository uses.

Enabling the mechanism in U-Boot requires `CONFIG_FIT_SIGNATURE` and `CONFIG_RSA` for RSA keys, and the legacy image format should stay disabled when you rely on required checks. This repository sets exactly those options in `buildroot-external/board/qemu-aarch64-optee-fit/uboot-fit.fragment`, including `CONFIG_FIT` and `CONFIG_FIT_VERBOSE`.

### Signing: from key to fitImage

You create one RSA key pair per setup. The helper refuses to overwrite an existing private key:

```sh
buildroot-external/board/qemu-aarch64-optee-fit/gen-key.sh <KEY_DIR>
```

Replace `<KEY_DIR>` with the key directory, for example `keys`. The command creates `<KEY_DIR>/fit.key` (private, keep it out of version control) and `<KEY_DIR>/fit.crt` (public certificate). Success prints `Created ... fit.key (keep private) and ... fit.crt`. The key is 2048-bit RSA, valid for 3650 days.

Next, U-Boot must carry the public key. After the U-Boot build, `buildroot-external/external.mk` runs `fdt_add_pubkey` with `-a sha256,rsa2048`, `-k <KEY_DIR>`, `-n fit`, and `-r conf` on U-Boot's device tree, then reassembles `u-boot.bin` from the binary and the key-carrying device tree. The key directory defaults to `$(BR2_EXTERNAL_QEMU_OPTEE_PATH)/../keys` unless you change `BR2_QEMU_FIT_KEY_DIR`.

Finally, the build signs the FIT. `buildroot-external/board/qemu-aarch64-optee-fit/fit-image.sh` compiles `qemu-virt-optee.dts` to `kernel.dtb`, gzip-compresses the kernel, and runs:

```sh
mkimage -f <WORK_DIR>/image.its -k <KEY_DIR> <WORK_DIR>/fitImage
```

The `.its` source describes the result. In `buildroot-external/board/qemu-aarch64-optee-fit/image.its`, the `kernel` image is type `kernel`, architecture `arm64`, operating system `linux`, gzip-compressed, load and entry address `0x44000000`, with a `sha256` hash. The `fdt` image is type `flat_dt`, uncompressed, also with a `sha256` hash. The `conf` configuration is the default, selects both images, and carries a `signature-1` node with `algo = "sha256,rsa2048"`, `key-name-hint = "fit"`, and `sign-images = "kernel", "fdt"`.

The script then checks the signature against the very key U-Boot carries, using `fit_check_sign` with the `u-boot-pubkey.dtb` produced during the U-Boot build. If that check fails, the build stops instead of shipping an image U-Boot would reject.

### Verification: bootm checks before booting

U-Boot verifies automatically when it loads a FIT with `bootm`. In this repository the boot is fixed: `CONFIG_BOOTCOMMAND` loads `fitImage` from `virtio 0:1` to `0x50000000` and runs `bootm 0x50000000`. There is no stored environment (`CONFIG_ENV_IS_NOWHERE`), no preboot script, and `CONFIG_BOOTDELAY=-2`, so nothing on the disk or in flash can change what U-Boot does. If verification fails, the command prints `FIT boot failed, resetting`, waits, and resets.

You can prove the check works with the negative test in the repository `README.md`: sign a `fitImage` with a different key, copy it onto the disk image, and boot. U-Boot must report `Failed to verify required signature` and reset. A plain `make` restores the good image.

### Why the device tree is fixed here

QEMU generates a device tree at run time, and nobody can sign a file that does not exist at build time. This repository therefore uses a fixed `buildroot-external/board/qemu-aarch64-optee-fit/qemu-virt-optee.dts` for both jobs: as U-Boot's control device tree, where the public key is added, and — signed inside the FIT — as the device tree for Linux. A patch in `buildroot-external/board/qemu-aarch64-optee-fit/uboot-patches/` makes U-Boot use its own control device tree instead of a prior-stage one when `FIT_SIGNATURE` is enabled. The trade-off is that the `.dts` must match the machine: this setup is fixed to 4 CPUs, 1 GiB RAM, and PCI virtio devices, and changing `-smp` or `-m` requires changing the `.dts` too.

## Example: the pieces in this repository

| Piece | File | Role |
|---|---|---|
| Key pair | `<KEY_DIR>/fit.key`, `<KEY_DIR>/fit.crt` | Private signing key and public certificate |
| FIT source | `buildroot-external/board/qemu-aarch64-optee-fit/image.its` | Describes kernel, device tree, and the signed `conf` |
| Fixed device tree | `buildroot-external/board/qemu-aarch64-optee-fit/qemu-virt-optee.dts` | U-Boot control DT and signed Linux DT |
| U-Boot settings | `buildroot-external/board/qemu-aarch64-optee-fit/uboot-fit.fragment` | `CONFIG_FIT_SIGNATURE`, `CONFIG_RSA`, fixed boot command |
| Key embedding | `buildroot-external/external.mk` | `fdt_add_pubkey` hook after the U-Boot build |
| Signing script | `buildroot-external/board/qemu-aarch64-optee-fit/fit-image.sh` | Builds `fitImage` with `mkimage`, checks it with `fit_check_sign` |
| Key generation | `buildroot-external/board/qemu-aarch64-optee-fit/gen-key.sh` | Creates the RSA 2048 key pair |

Changing the key, the `.dts`, or U-Boot settings requires `make uboot-dirclean arm-trusted-firmware-dirclean all`, because the key-carrying U-Boot must also be the one packed into the TF-A firmware image. Changing only the kernel needs `make linux-rebuild all`.

## When not to use it

FIT signing protects the kernel and the device tree that U-Boot boots. It does not protect everything else:

- `qemu_fw.bios` itself — the TF-A firmware image that contains U-Boot — is not signed by this mechanism. Anyone who can replace the firmware image replaces the trust anchor.
- The root file system is not protected. A signed kernel can still boot an unsigned root file system.
- Signing is not encryption. The FIT contents are readable by anyone who can see the file. Signing proves origin and integrity; it does not hide the kernel.
- The fixed device tree is a QEMU-specific compromise. On real hardware, a board-specific device tree built at image time is usually available, and you do not need this workaround.

Use FIT signing when U-Boot is the first component you trust and you need it to reject kernels and device trees from other builds or other authors. If your threat model includes replacing U-Boot or the firmware image itself, you need a lower-level mechanism that authenticates U-Boot before it runs.

## Further reading

- U-Boot FIT signature verification: <https://docs.u-boot.org/en/v2025.01/usage/fit/signature.html>
- Signed FIT variant and negative test in this repository: `README.md`, section "Signed FIT variant"
- The `.its` source and signing script: `buildroot-external/board/qemu-aarch64-optee-fit/image.its` and `buildroot-external/board/qemu-aarch64-optee-fit/fit-image.sh`

## Known gaps

- This guide covers RSA 2048 with SHA-256 only, because that is what this repository uses. U-Boot also supports other algorithms, for example ECDSA, and this guide does not describe them.
- `fdt_add_pubkey` is documented here only through its use in `buildroot-external/external.mk`. This repository does not carry its upstream manual page, and the U-Boot documentation page used for this guide describes key embedding with `mkimage -K` instead.
- `fit_check_sign` is a host tool from the U-Boot tools build used by this repository (`BR2_PACKAGE_HOST_UBOOT_TOOLS_FIT_SIGNATURE_SUPPORT`). It is not installed as a system tool on the host used to write this guide.
