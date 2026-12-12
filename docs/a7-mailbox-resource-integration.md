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

## Implemented follow-up: one PMIC client after descriptor validation

The existing read-only SRAM probe now has a separate experimental compatible,
`samsung,exynos7885-acpm-pmic-channel-probe`. This is an A7-specific
initialization path alongside the diagnostic; the generic GS101 protocol is
unchanged. No DTS uses or enables this new compatible.

Before mapping SRAM, the new mode requires exactly one mailbox specifier,
one argument equal to channel 2, and the A7 prototype provider compatible.
It reuses the existing bounded descriptor decoder, including firmware prefix,
queue geometry, disjoint-memory and index checks. Both queues must be empty
before allocation. The mode makes exactly one `mbox_request_channel()` call
with a persistent devm-allocated client; it never iterates over the firmware
channel count. Deferred probe and mailbox allocation errors propagate.

A devres cleanup action releases the mailbox on a later probe error or device
removal. A second descriptor sample after allocation rejects changed firmware
geometry and nonempty queues. These stable observations are not a firmware
lock or proof of physical ownership. The driver sends no mailbox message,
writes no SRAM and registers no regulator/ACPM PMIC operations. A functioning
transaction path is still required.

The prior December 1 descriptor/probe and boot packaging commits from local
branch `work/a7-acpm-sram-probe` were merged into this working branch before
the change. They were reused rather than reconstructed. Kconfig now requires
MAILBOX because the probe object references the mailbox client API.

The initial direct composite-object target had no Kbuild rule. The corrected
`drivers/firmware/samsung/built-in.a` target succeeded and the archive contains
the probe, descriptor and SRAM-ABI AArch64 objects. Direct archive invocation
emitted an overriding-recipe warning; it did not prevent compilation/archive
creation. The probe object's observed SHA-256 is
`1ac03581ce5950eda19108f6e382e53392c0d46b3fc8730d770b7c9b7da8a241`.
The existing config/output tree and toolchain were reused. A full Image was
not rebuilt and the on-disk earlier Image does not contain this new change.

`tests/native/test_a7_pmic_channel_probe.c` compiles the **actual probe C and
descriptor decoder** with host kernel API stubs. Thirteen scenarios cover:
single successful allocation/persistent client, wrong machine, extra DT
specifier, wrong channel, wrong provider, extra memory resource, malformed
descriptor, busy queue, deferred mailbox, cleanup-registration failure,
invalid descriptor after allocation, valid-but-changed geometry after
allocation, and the old diagnostic mode making no mailbox request. The
harness explicitly simulates driver-core devres cleanup after return.
This tests the implementation's decisions; it does not execute the real
kernel mailbox framework, locks, DT parser, MMIO, interrupts or firmware.

All **357 Python tests** passed locally, including that native harness.
The next implementation dependency is a serialized PMIC read transaction
using the already-tested read-frame/queue helpers, with actual timeout,
firmware response and IRQ ownership handling. Channel acquisition alone
does not establish usable S2MPU08 voltage control or an Android 17 boot.

## Follow-up: retain validated private channel state and reject observed ring movement

The earlier probe checked descriptors and empty queues before and after
mailbox acquisition but accepted an empty ring whose front and rear had
both advanced. That is a detectable observation change during acquisition,
even if it does not prove which participant caused it. The experimental
probe now compares all four ring indices across the two validated snapshots
and fails with EIO if any moved. The persistent private allocation retains
the acquired mailbox and initial descriptor snapshot only after the
second validation. The diagnostic-only path retains no mailbox.

Native host harness adds three failure cases (empty TX advanced, empty
RX advanced, RX becomes nonempty), checks private channel retention on
success and no publication on failure. Existing cleanup behavior remains.
The resulting 16-case harness runs actual probe C with stubbed kernel APIs.
A full cycle between samples can still escape detection; neither unchanged
indices nor an acquired mailbox establishes firmware synchronization.
No transaction, SRAM write, IRQ handling, regulator enable, production DTS
or bootable Image is added. Actual AArch64 compilation of this new delta
and live firmware validation remain outstanding.

## Follow-up: compile-time read planner integration

The diagnostic composite now includes the existing read planner and frame
encoder objects in its default-off Kbuild patch. After successful channel
acquisition and descriptor revalidation, the probe performs an ordinary-RAM
planning check using the validated TX indices and a synthetic TOP/register
zero request and fake clock. These inputs are test values, not a hardware
read or a firmware timeout specification. The temporary lifecycle is
discarded, and private channel state is published only if planning succeeds.
The native driver harness now links the same planner and encoder, tests
invalid and full TX geometry and verifies no mock SRAM bytes change.
The probe still sends no message, consumes no RX entry, uses no live
timeout, and enables no regulator or DTS node.
