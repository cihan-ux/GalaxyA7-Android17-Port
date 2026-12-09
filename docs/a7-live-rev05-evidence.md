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
