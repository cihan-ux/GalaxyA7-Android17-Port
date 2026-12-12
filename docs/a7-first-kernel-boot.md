# First kernel boot — independent of Android 17 GSI

2026-12-04: user redirected development toward first on-device kernel
bring-up, rather than completing Android 17 HALs or PMIC write support
before any boot evidence. Preserve the current system, vendor and userdata.
No flashable artifact or approval to flash exists.

## Milestones (ordered by dependencies)

1. Obtain live board memory/firmware reservations and revision evidence
   from a working stock-based kernel, preferably an already installed
   recovery with privileged ADB. Do not install root or change SELinux
   just to run the collector. Stock recovery may expose no shell.
   Never substitute a Galaxy A8 map or the 2005 MiB static factory map
   for the observed 4 GB device. The live FDT, if readable, must remain
   private on the user's computer (it can contain identifiers).
2. Prepare a separate minimal A7 modern DTB set using live evidence.
   Establish CPU, GIC, timer, PSCI, clocks and usable console evidence.
   Leave ACPM, MMC, display, modem and other unverified devices disabled.
   The modern SoC DTS currently does not establish USB gadget support;
   do not promise ADB or a visible screen from this kernel.
3. Build a small static ARM64 PID 1 and initramfs independently.
   The new first-boot/init.c reports A7_FIRST_USERSPACE_ENTERED and,
   if devtmpfs, proc and sysfs mounts succeed, A7_FIRST_USERSPACE_READY.
   It mounts no block device and never starts Android. It stays alive.
   The CI cross-compiles the executable, verifies static ARM64 ELF,
   runs a QEMU user-mode smoke test and a generic ARM64 virtual kernel
   boot with reproducible CPIO. No usable phone boot image is made.
4. Establish an observable and reversible first test: trusted recovery,
   stock boot restore path, backup and a proven console or persistent
   log transport. Kernel entry, first userspace and Android startup
   are separate milestones. Do not reserve guessed ramoops memory.
   A correct Android boot header and size do not prove Samsung bootloader
   acceptance or safe RAM mapping. No flash until explicit approval
   and model-matched recovery procedure.
5. After first userspace evidence, work toward storage and USB, then
   stock-based recovery/Android, then GSI compatibility. Root on a
   compatible working Android/recovery is a diagnostic option, not a
   substitute for kernel drivers. Preserve the Android security policy.

## Read-only evidence from existing recovery

If recovery already supports a privileged shell, on the host run:
```sh
adb -d shell id
cd ~/GalaxyA7-Android17-Port
python3 tools/collect_a7_memory.py --output "$HOME/A7-analysis/a7-memory-recovery.json"
```
Share only the sanitized report after review. If available, a local copy
of /sys/firmware/fdt can help verify header reservations and chosen
properties, but must not be uploaded or committed wholesale. A recovery
kernel may differ from stock boot in its FDT and allocation decisions;
record its identity with uname -r. Failure to read is not evidence of
missing RAM. Do not wipe, flash, mount storage RW or install root for
this step.

## Exynos source integration gate

The Rev05 memory lab has compiled successfully (CI run 48971831840).
Three banks total 4053 MiB, ten fixed regions total 214437888 bytes.
Dynamic/bootloader reservations are still unresolved.

The separate [RAM-only integration workflow](../.github/workflows/a7-ram-kernel-integration.yml)
builds the **same pinned Exynos7885 source** (Linux 6.15-rc1,
c9639f4bb4a8b307dea059b404d5f0a8b0fe0e4c), verifies the resolved
configuration and core driver objects, and compiles the Rev05 DTB.
It attempts a virtual boot using QEMU's own GICv2/PL011 DTB, four
Cortex-A53 CPUs and an external RAM-only CPIO. PID 1 reports the number
of online CPUs and tests monotonic time across a 100 ms sleep. The
A7 DTB is **not** passed to QEMU; Exynos silicon, bootloader and
console are not emulated. The build preserves only evidence.

### Core-source comparison (not hardware validation)

Compared pinned modern SoC DTS with legacy source
[6020dfa8](https://github.com/exynos7885-dev/kernel_samsung_exynos7885/blob/6020dfa8315134187f07ca903c9d2ed7ee0256f5/arch/arm64/boot/dts/exynos/exynos7885.dtsi):

- Six Cortex-A53 and two Cortex-A73 MPIDRs agree. PSCI method is SMC;
  CPU suspend/off/on function IDs match (0xc4000001, 0x84000002,
  0xc4000003).
- GIC register bases match (0x12301000, 0x12302000, 0x12304000,
  0x12306000). CPU interface size differs: legacy 0x1000 versus
  modern 0x2000. Do not infer actual mapped hardware behavior.
- Timer PPI indices 13/14/11/10 match. Legacy flags 0xff01 describe
  a rising edge; modern flags select level low, matching the modern
  arm_arch_timer driver's supported level triggers. The legacy DTS
  explicitly sets 26 MHz, whereas the modern timer reads CNTFRQ.
  The modern binding discourages overriding clock-frequency except
  for broken firmware. Read actual counter-rate evidence before
  changing these declarations.
- Legacy UART2 logging at 0x13820000 is described; board bootargs use
  console=ram. The modern UART has an exynos5433 fallback supported by
  samsung_tty for normal serial, but no matching earlycon declaration
  for the DTS compatible strings in the pinned driver. No established
  physical logging interface or safe persistent RAM console exists.
  Do not copy the legacy bootargs, force a generic UART earlycon, or
  select a guessed ramoops address.

No display, storage, network or USB is enabled in the RAM-only
configuration; this is a laboratory configuration independent of
the Android configuration and does not replace it.

## Local Android/Termux diagnostics (no PC required)

If Python and a privileged shell are already available on the working A7,
the standalone read-only collector can run locally:

```sh
su -c "$PREFIX/bin/python $HOME/GalaxyA7-Android17-Port/tools/collect_a7_memory.py --local --output $HOME/a7-live-boot-evidence.json"
```

Use the existing checkout path or adjust it to the actual local path. The
output is a new private JSON file; it is never uploaded automatically.
Review before sharing. In local mode the collector additionally records
dynamic reservation alignment/allocation ranges, no-map/reusable flags,
the FDT header reservation table, numeric timer properties, current
clocksource, allowlisted console names and counts of known pstore record
types. It reads no pstore log contents and exports neither raw FDT nor
bootargs. Missing properties remain unknown; the report is not permission
to boot or flash. No device settings, storage partitions or firmware
are modified.
