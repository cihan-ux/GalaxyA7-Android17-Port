# Live SM-A750F rev05 evidence (2026-12-09)
Android 11 / vendor SDK 30. Source: user-provided a7_final_report.txt and a7_advanced_report.txt. Raw dumps are not published.

## LP metadata
512-byte sectors; SYSTEM 4093640704 bytes, VENDOR 520093696, ODM 570425344. All current extents on SYSTEM: system 2048+3183856, vendor 3185904+540584, product 3726488+2074280, odm 5800768+1384, system_ext 5802152+1608496. Group maximum 4878169856 bytes. Do not flash a raw GSI to physical SYSTEM.

## Live DT memory (base, size)
- 0x80000000, 0x3d500000
- 0xc0000000, 0x40000000
- 0x880000000, 0x80000000
- 0x900000000, 0 (omit)

Fixed reservations (base, size): abox e9400000/400000; cp logging fdc00000/2000000; dram test 80002000/200000; framebuffer ec000000/1400000; GNSS ffc00000/400000; modem f5400000/8800000; debug 80000000/1000; seclog c0000000/80000; TIMA b8000000/200000; WiFi e9000000/400000. Dynamic reservations require separate review. Do not assume bootloader preserves these values.

## Storage
mmc0 = 13500000.dwmmc0, mmc1 = 13550000.dwmmc2. Regulator summary associates vmmc/vqmmc with dwmmc2, not internal eMMC. Keep eMMC disabled until power and clock review. Android version remains undecided.

## Separate Rev05 memory lab (not a boot candidate)

The new [Rev05 memory lab DTS](../port/linux-6.15/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte-rev05-memory-lab.dts) retains the rev03 family peripheral restrictions, specializes the lab identity to revision 5, and encodes all three nonzero observed banks using the SoC's two address cells and one size cell. The mapped capacity is 4053 MiB before reservations; this is not Linux MemTotal. Ten fixed reservations are copied from the sanitized live evidence and conservatively marked no-map (not a claim about the exact original flags). No dynamic reservation or live FDT header reservation has been inferred.

[CI](../.github/workflows/a7-rev05-memory-lab.yml) builds the DTB against the pinned Linux 6.15-rc1 Exynos source and checks exact addresses/sizes, containment, non-overlap, disabled peripherals and inherited core declarations. It also rejects deliberately corrupted DTB copies. The earlier three revision lab DTBs remain unchanged. The workflow publishes validation evidence only, not a flashable file.

Outstanding before physical boot: exact live reservation flags and dynamic/header reservations, bootloader fixups/load addresses, PSCI/clock/GIC/timer behavior, observable console or persistent log transport, and a tested restore procedure. Generic QEMU Linux 6.15 successfully reached RAM-only PID 1, but that does not demonstrate Exynos7885 boot.
