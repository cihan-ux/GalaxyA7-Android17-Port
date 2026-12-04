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
   runs a QEMU user-mode smoke test (not a kernel boot), and produces a
   reproducible CPIO. No usable boot image is made in this step.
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
