# Android 17 lightweight GSI: implementation and local collaboration

2026-12-04. Active branch **dev/android17-gsi**. The owner now reports the
physical SM-A750F is on **stock Android 10/API 29**, firmware A750FXXU5CVG1,
kernel **4.4.177-22371317**, VNDK **29**, `ro.vndk.lite=true`, SELinux Enforcing.
Phone RAM/storage are nominally 4/64 GB. Earlier Android 11 was a working
device reference, not the phone's current environment. Its retrofit dynamic
partition configuration must not be applied to stock as a measured fact.
The new report supersedes assumptions about the currently installed ROM.

## Implemented in this branch

- `config/a7-gsi.json` separates owner-reported device facts, unresolved image
  variant, unknown physical partition size, and checksum-pinned GSI inputs.
- `tools/collect_a7_gsi.py` runs only allowlisted read-only USB ADB commands.
  It exports ABI, VNDK/root/slot properties, filtered mount layout, SELinux
  state and selected kernel flags. Local config.gz and VINTF XML are summarized;
  raw files, HAL instances, mount block identifiers, serial/IMEI, EFS,
  fingerprints, logs and ADB stderr are not exported. ADB errors stay unknown.
- `tools/prepare_a7_gsi.py` verifies the known raw-image hash, ext geometry,
  read-only e2fsck, Android 17/SDK37 properties and actual ARM64 init ELF.
  Metadata separates successful inspection from device compatibility.
- `tools/stage_a7_gsi_source.py` verifies the exact upstream base.mk Git blob,
  applies a real source patch in a NEW directory and adds the VNDK29 fragment.
  It never overwrites a checkout. The patch enables neverallow validation
  and ADB authentication that the inspected upstream base disables.
- `.github/workflows/a7-android17-gsi-prepare.yml` tests and stages the source
  delta automatically. Its optional manual image job checks resources,
  downloads the pinned vanilla base, verifies/decompresses it and uploads
  metadata only. A green inspection job is not a successful A7 ROM build.

## Verified base and real remaining blockers

Existing raw GSI reused locally: `/workspace/scratch/a7-gsi-20261029.ext4`,
SHA-256 `b200c87fa58aaa24bb1299b0e3c624a0a7421d9b86872f2476722f95f67c9df0`.
No second image download was needed. The new preparation tool passed against
that image: ext4 block size 4096, filesystem bytes 2,362,335,232, image bytes
2,400,296,960, e2fsck exit 0, SDK37/release17, AArch64 ELF64 init.

| Requirement | Finding | Consequence |
| --- | --- | --- |
| Kernel | Reviewed netbpfload rejects <4.9 at its first gate and requires >=5.10 for Android17 | Both reported stock 4.4.177 and reference 4.4.302 fail. A syscall config flag is insufficient; no kernel spoof/bypass patch is included. |
| Vendor | Actual GSI has `com.android.vndk.v31..34` APEX; no v29 package in inspected APEX dirs | Source fragment requests v29, but packaging, linker namespaces, VNDKLite and HAL ABI remain unvalidated. |
| GSI layout | ARM64 SoC, physical A-only, non-SAR property | Does not establish arm64 vs a64 userspace/Binder combination or compatible a/ab-style GSI boot adaptation. Diagnostics required. |
| Space | 2.24 GiB raw image; owner reports approximately 3.6 GiB mounted system capacity | Capacity is not an exact physical partition size. No resize/repartition recommendation. |
| Security | Upstream base.mk sets neverallow ignore and insecure ADB defaults | Source patch reverses those settings. Full Android policy compilation may expose legitimate porting errors; it has not run. |
| Hardware | No Android17 handset evidence | Graphics, audio, Wi-Fi, Bluetooth, modem, camera, GPS, fingerprint, hardware decode and performance **Not tested**. |

No memory/LMK/heap/ZRAM or animation tuning is applied before a bootable
baseline and measurements. The vanilla candidate has no bundled GApps by
release provenance; package minimization and battery/performance claims need
real boot data. Existing hardware services and policy are retained in the
source fragment. No proprietary Samsung file was added.

## Source verification

`git ls-remote` observed on December 4:

- AOSP `platform/manifest`, `android17-release`: `29ace668ae756c7b8917c57abb440f6518844b0c`.
- AOSP tag `android-17.0.0_r1`: tag object `7a9e46ba6ed424f922a3457f4964e67e0b966201`,
  peeled commit `5bc9a7ce1cd78dd53613bbfd0ebf506e1e4adb0f`.
- LineageOS/android `lineage-24.0`: `2e157d012282049c6fd0b78245b30d739c06b310`.

The already inspected GSI embeds Treble source
`cawilliamson/android_device_phh_treble@ad694645eb591f00b3acced10b546397812435ec`.
Its generator distinguishes physical layout suffixes from `arm`, `a64`
(32-bit ARM with 64-bit Binder) and `arm64`. Its a-style target also inherits
`base-sas.mk`; selecting it solely from the lack of slots is not justified.
`old-vndk.mk` sets extra VNDK versions 28/29. The embedded manifest includes
AOSP `platform/prebuilts/vndk/v29@bef5d37dda9360940964f097d612c8032e140961`;
its Android.bp was retrieved and defines v29 config modules for ARM/ARM64.
Only the needed source files were fetched. No complete sync or source build.

## Linux Mint: one sanitized report to share

In your local checkout on branch `dev/android17-gsi`, run:

```sh
python3 tools/collect_a7_gsi.py \
  --config "$HOME/A7-analysis/config.gz" \
  --manifest "$HOME/A7-analysis/manifest.xml" \
  --vintf-dir "$HOME/A7-analysis/vendor-vintf" \
  --output "$HOME/A7-analysis/a7-gsi-sanitized.json"
python3 -m json.tool "$HOME/A7-analysis/a7-gsi-sanitized.json"
```

Use working USB ADB with a single connected Android device; `adb -d` refuses
ambiguous devices. No root is requested. The output name must be new. Review
the JSON, then share **only that JSON in the chat**. Do not attach config.gz,
raw vendor dumps, EFS or binaries. This workspace cannot access files under
your Linux Mint home directory, and no phone connection is assumed.

## Build preparation and next action

For a source checkout at the pinned Treble revision:

```sh
python3 tools/stage_a7_gsi_source.py --base-mk device/phh/treble/base.mk \
  --output-tree /tmp/a7-gsi-source-delta
```

Review the staged delta; integrate base.mk and its extra fragment into the
chosen **vanilla** product only after layout/Binder diagnostics resolve the
selection. Do not replace the A7 device tree or vendor tree. The files stage
successfully; actual Android make/Soong selection, VNDK29 packaging and full
SELinux compilation remain untested. A full builder is necessary only when
source compilation is required, not for these diagnostics/preparation steps.
The manual image workflow needs 5 GiB disk and 2 GiB effective host RAM with
a 20-minute limit; these are inspection budgets, not full AOSP budgets.

No flashable A7 adaptation has been generated because the kernel gate,
VNDK29/VNDKLite, layout and policy dependencies are unresolved. No system.img
is published under an A7-compatible label. Before any later flash proposal,
verify the exact recovery and stock restoration procedure and obtain explicit
phone-write approval. Next external input is the sanitized diagnostic JSON;
next off-device engineering is the missing legacy VNDK/linker/ABI closure
and a viable kernel/BPF implementation while preserving enforcing checks.

## Physical-device diagnostic follow-up (2026-12-04)

Owner-reported, not independently collected: fixed SYSTEM/VENDOR/ODM/BOOT/RECOVERY; EXT4 system/vendor/ODM; early kernel mounts for system/vendor; userdata forceencrypt=footer; non-updatable APEX property; Binder IPC and binder/hwbinder/vndbinder, ashmem, seccomp and CONFIG_BPF enabled; BPF_SYSCALL, BPF_JIT and OVERLAY_FS disabled. Root access was not detected. Raw local files have not been inspected here.

CONFIG_BPF is not equivalent to a usable bpf() syscall or JIT. The reviewed GSI loader rejects the 4.4 kernel independently of these flags. Do not merely flip flags or spoof kernel versions. Audit the maintained kernel path for verifier, map/program types, helpers, cgroup/network attach support, bpffs, JIT, SELinux and runtime loader compatibility. Keep the 6.15 prototype separate from a working device baseline; it has not booted the phone.

The collector now attempts the physical SYSTEM by-name alias and reads the resolved partition's sysfs size (512-byte sectors), rejecting conflicting aliases, virtual devices and malformed values. Permission failures remain unknown. It exports no raw block names. Existing df remains a filesystem capacity only. The additional configuration fields are allowlisted. The preparation report adds explicit BPF flags and rejects size claims without reviewed provenance. No size has yet been measured on the handset.

Raw EXT4 is an inspection candidate, not a selected flash format. The pinned image's raw length is 2,400,296,960 bytes; even if it fits, reserve/AVB/footer requirements and boot ramdisk/root layout need verification. Fixed A-only is not proof of an a-style GSI; inspect init and mount handoff, Binder/userspace ABI and VNDKLite separately. Do not repartition, change userdata encryption, disable verified boot, or use overlayfs as a substitute for correct root layout. Non-updatable APEX on stock does not prove that Android 17 APEX packages can activate.

Upstream references: https://source.android.com/docs/core/tests/vts/gsi ; https://source.android.com/docs/core/architecture/partitions/system-as-root ; https://android.googlesource.com/platform/packages/modules/Connectivity/+/5f020a5ab853acf2a5a3ece263de716987c3f0d0/bpf/loader/NetBpfLoad.cpp .

Re-run the sanitized collector using a new output filename. Test coverage added for valid/ambiguous physical geometry and disabled BPF flags; actual handset and full regression execution pending.

## First physical handset collector run (2026-12-04)

Owner executed the updated collector on the attached SM-A750F. Sanitized
evidence (not a boot test): arm64-v8a primary ABI, arm64 bionic, vendor lib64
present, Treble enabled, VNDK29/VNDKLite, boot flash locked=0, verified boot
state orange, enforcing SELinux, Linux 4.4.177-22371317. ARM64 is now the
supported userspace candidate; Binder width is still unknown because
CONFIG_ANDROID_BINDER_IPC_32BIT was not reported. BPF_SYSCALL, BPF_JIT,
NET_CLS_BPF, NET_ACT_BPF and OVERLAY_FS are explicitly disabled. CGROUP_BPF
and BPF_FS remain unknown, not disabled by inference.

The live mount report shows /, /vendor and /odm as ext4 on device-mapper,
without a separate /system mount. The false system_root_image property is
not sufficient to infer non-SAR on Android 10; see
https://source.android.com/docs/core/architecture/partitions/system-as-root .
Confirm mount roots, backing physical partitions and boot handoff before
selecting any Treble image suffix. The collector reported filesystem capacity
3,954,089,984 bytes; the raw candidate is 2,400,296,960 bytes. These are not
proof of partition fit. SYSTEM by-name sysfs probe failed; physical capacity
remains null. Inspect the physical partition uevent PARTNAME and sysfs sector
count read-only, or compare against the matching stock firmware PIT offline.
A firmware PIT alone is reference geometry, not proof of the currently
installed partition table.

VINTF list was empty because the run omitted local manifest arguments; no
claim that HAL manifests are absent. Repeat with the existing manifest and
vendor-vintf directory. No phone modifications or new flash image produced.

## Stock PIT and vendor manifest checkpoint (2026-12-04)

Owner extracted A7Y18LTE_EUR_OPEN.pit from matching A750FXXU5CVG1 CSC.
SYSTEM: entry 23, MMC device type 2, identifier 20, start 425984,
7995392 sectors at 512 bytes = 4093640704 bytes (3.8125 GiB).
The live alias resolves to mmcblk0p20, but sysfs and /proc/partitions
return permission denied. Factory geometry is a reference, not a live
measurement. The pinned raw image (2400296960 bytes) leaves 1693343744
bytes nominally before AVB/footer/reserved-space requirements. No resize
or repartition is indicated by this evidence. Live capacity stays null.

The live config also reports ARM64 4K pages, 39-bit VA, HAVE_BPF_JIT=y,
HAVE_EBPF_JIT=y, SECCOMP_FILTER=y. BPF_SYSCALL and BPF_JIT remain disabled.
Architecture support is not a functioning BPF implementation.

The sanitized v3 report contains one manifest with target-level 1.
Other files have unspecified levels. This is not a merged manifest.
The previously inspected pinned image contains system FCM files 7, 8,
202404, 202504, 202604 and an unnumbered device matrix
(see android17-prebuilt-gsi-assessment.md). Level 1 is absent from that
system inventory; other partition matrices and the actual merged
checkvintf result have not been checked. AOSP FCM lifecycle and match
rules: https://source.android.com/docs/core/architecture/vintf/fcm and
https://source.android.com/docs/core/architecture/vintf/match-rules .
Do not raise target-level to silence validation.

Representative advertised stock HALs: audio/effect 2.0, graphics composer
2.1, allocator/mapper 2.0, camera provider 2.5 and Samsung provider 3.0,
Wi-Fi 1.3, supplicant 1.2, hostapd 1.1, Bluetooth 1.0, GNSS 2.0,
fingerprint 2.1, sensors 1.0, keymaster 3.0, OMX 1.0. Radio entries with
empty version lists need fqname-aware parsing; do not infer missing HALs.
These advertisements are not runtime hardware functionality tests.

The preparation report now explicitly distinguishes PIT reference fit
from physical fit and flags absent observed manifest levels against the
reviewed system matrix inventory. Added regression cases for both.
No GSI variant selected, no image exported, no device writes.
