# Android 17 A7 port: continuation log

**Updated:** 2026-12-04

**Latest steering:** use `dev/android17-gsi` and
[android17-lightweight-gsi.md](android17-lightweight-gsi.md). The owner now
reports the physical phone is on stock Android 10 / kernel 4.4.177 / VNDK29 /
VNDKLite. Android 11 and its dynamic-partition setup are reference evidence,
not the current stock layout. New read-only Linux Mint diagnostics, pinned
source patches and a GSI preparation workflow are implemented. Only the
sanitized local diagnostic JSON is requested from the owner; their local
config/vendor files are not available in this execution workspace.

**Goal:** build a flashable LineageOS 24.0 (Android 17) test ROM and reach the
home screen on the exact Galaxy A7 (2018).
**Current state:** a prebuilt Android 17 / SDK 37 ext4 GSI was downloaded and
checksum-verified. Its first BPF kernel gate rejects the working 4.4.302
kernel. The modern-kernel SRAM probe now has an A7 PMIC-only single-mailbox
acquisition mode, compiled as an AArch64 object and tested with host stubs;
it sends no messages. Boot/recovery build-rule integration is implemented and
verified against the old reference images. The first modern-kernel image
attempt is blocked because the three boot-capable A7 DTBs are not yet present
in the Linux 6.15 source. No Android 17 ROM has been built or flashed.

## Read this first in a new chat

Continue from [the GSI assessment](android17-prebuilt-gsi-assessment.md) and
[the PMIC channel checkpoint](a7-mailbox-resource-integration.md), then the
earlier evidence below. Prior branch `work/a7-gsi-compatibility`, draft PR #3,
is preserved as the starting point for `dev/android17-gsi`. Prior local work
from `work/a7-acpm-sram-probe` is merged and
preserved. The target is LineageOS `lineage-24.0`, which
the inspected manifest maps to AOSP `android-17.0.0_r1`. The exact phone
variant is Samsung Galaxy A7 (2018) **SM-A750F**, codename **`a7y18lte`**,
Exynos 7885. The user confirmed LineageOS 18.1 works on this handset. The
exact tested Android 11 source revision is uncertain; the historical pinned
device/common/kernel/vendor sources and October release are reference
evidence, not proof that this is the precise tested build.

Do not repeat completed source audits or the full Android 11 sync/build
without a newly identified missing dependency. Do not treat the experimental
Linux 6.15 Image as a bootable kernel. Phone boot and all hardware features
remain untested. Ask before any phone write, flash, or erase. Defer Android
11-versus-17 RAM measurements until Android 17 boots.

## Latest work and reproducible evidence

- Added `BoardConfig-boot.patch`, which selects the A7-specific
  `samsung-boot.mk` through the normal `BOARD_CUSTOM_BOOTIMG_MK` hook.
- Added an Android 17 Soong host module for `pack_samsung_boot.py` and Make
  rules that build a DTBH from the three board DTBs, wrap Android 17's AOSP
  header-v0 boot/recovery output, and enforce the configured partition size.
  The rules fail closed on AVB and alternate partition layouts.
- Updated the packer to accept an explicit partition limit; boot defaults to
  the verified 32 MiB BOOT size, recovery can use its own limit. Added tests.
- A host Make harness ran the standard installed-boot and installed-recovery
  rules with October reference inputs. Both outputs matched their references
  byte for byte. Boot SHA-256:
  `c4922359a06e1a2f0bbc10facbcd3a956752356e3be80f22436b6f3f6317ce2a`.
  Recovery SHA-256:
  `356fac67258906d59a22cb7e3c24f60d11bda6d19fa0878ecdaa42d1fb7987f0`.
  These are old Android 11 reference images, not Android 17 artifacts.
- A second host Make run used the Linux 6.15 Image and the separate lab DTB.
  It stopped before emitting images with:
  `Missing A7 board DTB out/obj/KERNEL_OBJ/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte_eur_open_00.dtb`.
  The rule requires the A7 revision DTBs `_00.dtb`, `_01.dtb`, and `_03.dtb`.
  Do not fabricate placeholders or substitute the lab DTB.
- The root cause is confirmed in source: the Linux 6.15 Exynos DTS `Makefile`
  has no A7 board DTB entries, and the modern source has only an identity
  scaffold plus separate eMMC, keys and ACPM lab DTS files. The build needs
  real revision-specific DTS sources **and** Kbuild entries before the
  Samsung packaging hook can see those three outputs.
- Ran the pinned `dtbhtoolExynos` directly on the existing Linux 6.15 lab DTB
  (renamed to the expected A7 filename in a disposable directory). It also
  rejects it with `model_info-chip ... is of invalid size` and
  `unable to locate any dtbs`. The lab DTS lacks Samsung's DTBH selection
  metadata. The pinned A7 sources define `model_info-chip = <7885>`, Android /
  Samsung platform strings, and revision ranges `0..0`, `1..2`, and `3..255`.
  Add and validate those fields on real revision DTBs; the lab output is not
  suitable for boot packaging.
- Retrieved the missing A7 legacy DTS include files from the pinned
  `6020dfa8315134187f07ca903c9d2ed7ee0256f5` source into the current host's
  scratch directory (about 120 KiB; no full sync). This confirms the board
  revisions are not interchangeable: rev00 differs in GPIO and fingerprint
  DTS and carries the I2C `0x48` touchscreen variant; rev01 covers hardware
  revisions 1–2 and uses a different GPIO include; rev03 covers 3–255 and
  changes GPIO and fingerprint configuration. No actual handset hardware
  revision has been supplied or measured. Existing detailed inventory warns
  that legacy RAM/carveouts and pin data still need modern binding and hardware
  validation; no memory map or `permissive` bootargs were copied.
- At this checkpoint, all **343 Python tests passed** and tracked-file
  `git diff --check` passed. The October payload harness verifies the host
  packaging integration only. It does not build Soong or a complete ROM.

The disposable harnesses and detailed command output from this run are under
`/workspace/scratch/a7-boot-hook-test.path`,
`/workspace/scratch/a7-boot-hook-build.log`,
`/workspace/scratch/a7-modern-boot-hook-build.log`, and
`/workspace/scratch/a7-boot-hook-tests.log` on the current execution host.
Those scratch paths may not survive a new environment; this file records the
results needed to avoid repeating them.

## Existing kernel and device evidence

- Linux 6.15 source pin: `c9639f4bb4a8b307dea059b404d5f0a8b0fe0e4c`.
  An incremental reduced-platform ARM64 Image was built at
  `/workspace/scratch/a7-kernel-out/arch/arm64/boot/Image`, size
  22,112,768 bytes, SHA-256
  `9252f90cc161baee5ee93b61414bdbb9e2f30ad8fd6d8f2542a83e8c094898d5`.
  It contains a diagnostic ACPM probe, but the separate lab DTB leaves that
  probe disabled. No live SRAM/MMIO validation was performed.
- Historical boot uses Samsung DTBH v2 with a 2,048-byte page and
  `SEANDROIDENFORCE`; the pinned host packer was rebuilt and reproduced the
  reference DTBH. The old 4.4.302 kernel is blocked by Android 17's
  `NetBpfLoad` kernel version gate (>=5.10 for Android 17.0).
- The old DTBs identify A7 board revisions and an SRAM location at
  `0x02052000` of size `0x1b000`, with firmware offset `0x4b80`. This is not
  sufficient evidence of modern board memory, power, or mailbox correctness.
  S2MPU08 regulator and ACPM transport support remain unresolved blockers for
  actual boot and hardware operation.
- Historical vendor blobs and source provenance have been audited, but the
  Android 11 vendor release uses FCM3-era declarations absent from the
  inspected Android 17 framework compatibility matrices. Vendor API, HAL,
  VINTF, and SELinux compatibility are unresolved.

See `docs/a7y18lte-s2mpu08-power-port-blocker.md`,
`docs/android17-source-compatibility.md`,
`docs/a2l5e0x1-working-lineage18-baseline.md`, and
`docs/working-lineage18-20261108-reference.md` for detailed evidence.

## Next engineering action

Find or develop actual SM-A750F/A7 board DTS support in the Linux 6.15 source
for revisions 00, 01, and 03, and register those DTS files in its Kbuild
Makefile. Compare the pinned 4.4 DTS files and available October release
DTBs against the existing Linux 6.15 kernel tree. Only port nodes whose A7
ownership, GPIOs, clocks, regulators, and memory regions can be verified from
source evidence. Do not map legacy reserved-memory blindly. Rebuild through
the verified normal packaging rules and follow each next error.

Before any large sync/build, check available disk space and execution limits.
Reuse existing sources and incremental outputs. A full Android checkout is
not present in this workspace; do not start a full Android 11 sync. The
experimental kernel Image is not a ROM or flashable artifact. Once a real
Android 17 artifact exists, report its path, SHA-256, exact device variant,
and test steps, then request the user's explicit approval before flashing.

## Follow-up: fail-closed A7 revision coverage at boot packaging

The documented October reference contains three different A7 board DTBs,
with Samsung selector ranges 0..0, 1..2 and 3..255. The previous packer
accepted a single DTBH entry or repeated revision ranges if each entry's
individual geometry passed. The normal Android boot/recovery Make hook
now passes --require-all-revisions. The packer checks exact coverage,
rejects duplicates/missing/overlapping selectors and rejects byte-identical
FDT payloads masquerading as distinct boards. The low-level packer API
keeps its previous default for isolated format research. Distinct FDTs
and correct selectors alone are not proof of valid device trees: memory,
pinmux, regulator, clocks, IRQ and real hardware behavior still need review.
The new tests are synthetic format tests, not real device-tree builds.

No new DTS node has been enabled and no PMIC transaction is implemented
in this checkpoint. The pinned older upstream DTS URLs could not be
reopened in the current environment; revision ranges are taken from the
existing October reference evidence in a2l5e0x1-working-lineage18-baseline.md.
The actual modern A7 board DTBs, S2MPU08/ACPM transport and complete
Android 17 boot still remain blocked. No phone writes or ROM export.
