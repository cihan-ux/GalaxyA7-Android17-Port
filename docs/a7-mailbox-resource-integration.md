# A7 mailbox resource integration checkpoint

2026-12-04. Continue from the checksum-verified ext4 GSI assessment in
[android17-prebuilt-gsi-assessment.md](android17-prebuilt-gsi-assessment.md).
Android 17 boot and S2MPU08/ACPM hardware communication remain untested.

## Implemented and compiled

The existing mailbox prototype mapped the first supplied MMIO resource
without checking the machine or physical range. The pinned
[legacy Exynos7885 DTS](https://github.com/exynos7885-dev/kernel_samsung_exynos7885/blob/6020dfa8315134187f07ca903c9d2ed7ee0256f5/arch/arm64/boot/dts/exynos/exynos7885.dtsi#L1873)
assigns two regions to its monolithic ACPM node:

| Resource | Start | Size | Intended split owner |
| --- | --- | --- | --- |
| AP2APM mailbox | `0x11c40000` | `0x1000` | Mailbox controller |
| Firmware SRAM | `0x02052000` | `0x1b000` | Protocol/discovery driver |

The split mailbox prototype now requires the `samsung,a7y18lte` machine,
exactly one memory resource matching the mailbox range, and validates it
before `devm_ioremap_resource`. Supplying the SRAM window or the old combined
node's two resources is rejected. Its channel-2 identity checks, optional
clock handling, and sole doorbell write are preserved. There is still no
bound device node, IRQ-mask initialization or working PMIC transport.

Reused `/workspace/scratch/linux615` at `c9639f4b` and
`/workspace/scratch/a7-kernel-out`, with the existing GCC 14.2 AArch64
toolchain. Only the changed source was copied into the scratch kernel.
The explicit object target passed; no full Image or platform rebuild ran:

```sh
PATH=/workspace/scratch/a7-tools/usr/bin:$PATH \
LD_LIBRARY_PATH=/workspace/scratch/a7-tools/usr/lib/x86_64-linux-gnu \
timeout 120 make -C /workspace/scratch/linux615 \
  O=/workspace/scratch/a7-kernel-out ARCH=arm64 \
  CROSS_COMPILE=aarch64-linux-gnu- -j2 \
  drivers/mailbox/exynos7885-acpm-mbox-prototype.o
```

The result is a genuine AArch64 relocatable ELF, SHA-256
`6399b89724b536d7219d5d5ebb57b9edc88ec3a8882b556b9adaab3e3fcf7175`.
It is not a boot image. Free disk before the object build was about 1.3 GiB.
The command reused the existing evaluated config and completed successfully
within its 120-second bound. The existing kernel/probe edits were preserved.
Full log on this execution host: `/workspace/scratch/a7-mailbox-resource-build.log`.

Added resource/machine-guard mutations to the existing source audit tests.
20 focused mailbox/stager tests and all **352 Python tests** passed locally.
These checks and compilation do not simulate a physical MMIO transaction.

## Next reproducible integration mismatch

The pinned modern `drivers/firmware/samsung/exynos-acpm.c`, function
`acpm_channels_init`, loops over all firmware channels. For each, it calls
`mbox_request_channel(cl, 0)` using the same DT specifier. The GS101 mailbox
returns an available software channel, while the A7 prototype's one-cell
specifier selects firmware channel 2 exclusively.

If a multi-channel A7 firmware table is combined with this unmodified modern
protocol and one `<mailbox 2>` specifier, the first request claims channel 2;
the second attempts the same channel and mailbox core `__mbox_bind_client`
returns `-EBUSY`. With a GS101-style zero-cell specifier the A7 prototype
instead returns `-EINVAL` immediately. This is a source-traced hypothetical
integration failure, not a handset trace. Neither combination was enabled.

Therefore adding an A7 OF match and changing the SRAM initdata offset alone
cannot make the GS101 protocol work. The next source change needs an A7
PMIC-only channel initialization path that validates the firmware descriptor
before claiming channel 2, preserving exclusive mailbox ownership. The local
read-only descriptor probe and snapshot parser from the separate
`work/a7-acpm-sram-probe` branch already exist and must be reused when that
path is integrated; do not reconstruct those checks or overwrite that branch.
Its live SRAM sampling, actual IRQ ownership and timeout behavior have not
been validated on the phone.

No DTS nodes were enabled, no SRAM/PMIC transactions ran, and no phone
operations were performed. The next gate remains real protocol/firmware
integration followed by a model-correct bootable kernel/DTB and authorized
handset testing.
