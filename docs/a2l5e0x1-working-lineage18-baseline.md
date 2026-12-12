# Working Android 11 baseline: A2L5E0X1 a7y18lte

Recorded 2026-11-10. **Research only; not an Android 17 boot claim.**

## User-confirmed runtime baseline

The user reports that LineageOS 18.1 (Android 11) by A2L5E0X1 runs on their **SM-A750F** (`a7y18lte`). The October 17 release is the working reference used here. Project notes disagree on whether the November 8 release was also tested. The handset's physical board revision and exact currently installed ZIP remain unconfirmed.

## October release evidence

The boot and vendor ZIP entries were read by byte range from the public [October 17 release](https://github.com/A2L5E0X1/lineage/releases/tag/a7y18lte-20261017) and checked against their ZIP lengths and CRCs. The full ZIP was not downloaded. Its published SHA-256 is `de3cc407bbb4ffa99f5d5f5f57fb2364218590a4280c81cf7b436b0605e0160a`.

- The embedded kernel build string identifies **Linux 4.4.302-g6020dfa83151** with Android Clang 11.0.2. The embedded evaluated config, SHA-256 `2154538845b05ce6b2e2656f6635f4acf4045301087847293c71663afe74125c`, enables 4 KiB ARM64 pages, Exynos ACPM, S2MPU08 MFD and regulators, and Exynos MMC. The pinned A7 device tree requests `lineage_a7y18lte_defconfig`. The device and common tree build revisions are still unconfirmed.
- The boot image contains an uncompressed 23,789,928-byte ARM64 kernel, an 837,764-byte ramdisk and a 489,472-byte Samsung DTBH section. All three shipped A7 device trees, spanning rev 0, 1–2 and 3–255, declare ACPM mailbox `0x11c40000 / 0x1000`, SRAM `0x02052000 / 0x1b000` and initdata offset `0x4b80`. The packaged memory nodes include two zero-sized high banks, so they do not determine the handset's final RAM map.
- The shipped vendor partition identifies Android 11, vendor SDK 30, and **VINTF target level 3**. It contains HIDL audio 4.0, camera provider 2.5, graphics allocator 2.0 and composer 2.4, Keymaster 3.0, radio 1.4 and a Wi-Fi 1.0 service fragment. It also contains `lib64/egl/libGLES_mali.so` and device and common vendor files. This establishes which interfaces and files shipped. Their original stock firmware extraction and Android 17 runtime compatibility are unverified.

At the time identified by the October kernel build string, the public
`lineage-18.1` device and common branch candidates were
`f17643ba01010c45b628d5acb8f48350ded61606` and
`1b0e8ced1860abed0810d853a60215f111048d05`. The later common research pin
`f2ce8d2093711026f021cba7036334d381d455ef` differs from the October candidate
only in `sepolicy/vendor/tee.te`. The release has no resolved source manifest
establishing the actual device and common checkout revisions.

All 188 regular files under the pinned vendor repositories' `proprietary/vendor/`
paths matched their Git blob IDs in the October vendor image. The
[research manifest](../manifests/lineage-18.1-research.xml) pins 129 device
files at `5e79a4f2536f755a1356636794df4b1bf0cfe780` and 59 common files at
`51a9202e8b6d5e4852fdfbb31e5cd1e6769599af`. Matches include the camera
module, NFC configuration, radio daemon and Mali GLES library. The pinned
extraction list names SM-A750FN firmware. The matching bytes establish the
October release's reusable vendor inputs while the original extraction
provenance for SM-A750F remains unknown.

## Public OTA records

- 2026-10-17: [OTA metadata history](https://github.com/A2L5E0X1/lineage/commit/d2629c97a7d7374c079cea83de3d01de3ed3b199). This is the user's reported working build date.
- 2026-11-08: [Release a7y18lte-20261108](https://github.com/A2L5E0X1/lineage/releases/tag/a7y18lte-20261108), artifact `lineage-18.1-20261108-UNOFFICIAL-A2L5E0X1-a7y18lte.zip`, 742826234 bytes, SHA-256 `926cd48efb2a4b024e85bec06cdfedcbb9ca34ed4db9c458c6949b8a606d6c0d`. **This newer release was not reported as installed or tested by the user.**
- [Release changelog](https://github.com/A2L5E0X1/lineage/blob/master/docs/changes/exynos7885/exynos7885.md) reports 2026-11-08 fixes for first-boot splash stalls and a PC wake/USB deadlock, plus security patches. These are maintainer statements, not independently reproduced tests.
- [Device metadata](https://github.com/A2L5E0X1/lineage/blob/master/docs/_data/devices/a7y18lte.yml) lists SM-A750F/FN/G/GN, Exynos 7885, Mali-G71 and original Android 8.0. This supports the Android 8 launch/API-26 research direction, not binary interchangeability.

## Existing source baseline to correlate

Our research manifest already pins `exynos7885-dev/device_samsung_a7y18lte@f17643ba01010c45b628d5acb8f48350ded61606`, `device_samsung_exynos7885-common@f2ce8d2093711026f021cba7036334d381d455ef`, and `kernel_samsung_exynos7885@6020dfa8315134187f07ca903c9d2ed7ee0256f5`. **Do not assert that the A2L5E0X1 release was built from these exact commits** without release build provenance. A newer kernel branch head exists and needs diff review; do not repin automatically.

## Next actionable compatibility investigation

1. Acquire the **public** October 17 ROM zip (or a local copy of the user's installed ROM) and verify the ZIP SHA-256 against its published release checksum before inspecting contents. Do not assume the November archive matches the installed October system.
2. Offline, list ZIP entries and inspect `META-INF/com/android/metadata`, `payload_properties.txt` / `payload.bin` or `system.new.dat*` as applicable. Record actual packaging layout before selecting extraction tools.
3. Where legally permissible and with consent, inspect extracted boot image and vendor partition *locally* for kernel release, DTB/DTBO identifiers, firmware paths, `/vendor/etc/vintf` manifests, HAL names, SELinux contexts and library dependencies. Keep proprietary binary blobs, EFS, IMEI, radio calibration and personal data **out of this public repository**. Commit only sanitized inventories and reproducible public-source references.
4. Compare device-tree `BoardConfig`, kernel defconfig, DTS revisions, Wi-Fi/BT, graphics, camera, audio, RIL and fingerprint interfaces against Android 17's actual build requirements. Use a compatibility matrix with verified, unknown and blocked statuses, not inferred success.
5. The pinned historical 4.4.302 kernel still fails the LineageOS 24.0 NetBpfLoad minimum kernel-version gate (5.10 for API 3700, 5.15 for 3710). A working Android 11 ROM does **not** bypass this Android 17 blocker. Prioritize credible modern Exynos7885 kernel/board support and genuine assembled VINTF/SELinux tests.

## Safety and scope

No flashing, bootloader changes, ROM installation, repartitioning, private file uploads or PR merges. The source-level Android 17 prototype remains non-flashable. Preserve the user's functioning Android 11 installation.
