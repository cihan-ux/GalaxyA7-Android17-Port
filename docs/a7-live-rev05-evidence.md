# Live SM-A750F rev05 evidence (2026-12-09)
Android 11 / vendor SDK 30. Source: user-provided a7_final_report.txt and a7_advanced_report.txt. Raw dumps are not published.

## LP metadata
512-byte sectors; SYSTEM 4093640704 bytes, VENDOR 520093696, ODM 570425344. All current extents on SYSTEM: system 2048+3183856, vendor 3185904+540584, product 3726488+2074280, odm 5800768+1384, system_ext 5802152+1608496. Group maximum 4878169856 bytes. Do not flash a raw GSI to physical SYSTEM.

## Live DT memory (base, size)
- 0x80000000, 0x3d500000
- 0xc0000000, 0x40000000
- 0x880000000, 0x80000000
- 0x900000000, 0 (omit)

Fixed reservations (base, size): abox e9400000/400000; cp logging fdc00000/2000000; dram test 80002000/2000; framebuffer ec000000/1400000; GNSS ffc00000/400000; modem f5400000/8800000; debug 80000000/1000; seclog c0000000/80000; TIMA b8000000/200000; WiFi e9000000/400000. The fixed total is 212348928 bytes (202.512 MiB). The former 0x200000 dram-test size was a transcription error; the original cells encode 0x2000 (8192 bytes). The [canonical sanitized evidence](../config/a7-live-rev05-memory-reference.json) preserves the 12-byte big-endian reg values directly, and the DTB gate decodes them. Dynamic reservations require separate review. Do not assume bootloader preserves these values.

## Storage
mmc0 = 13500000.dwmmc0, mmc1 = 13550000.dwmmc2. Regulator summary associates vmmc/vqmmc with dwmmc2, not internal eMMC. Keep eMMC disabled until power and clock review. Android version remains undecided.

## Separate Rev05 memory lab (not a boot candidate)

The new [Rev05 memory lab DTS](../port/linux-6.15/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte-rev05-memory-lab.dts) retains the rev03 family peripheral restrictions, specializes the lab identity to revision 5, and encodes all three nonzero observed banks using the SoC's two address cells and one size cell. The mapped capacity is 4053 MiB before reservations; this is not Linux MemTotal. Ten fixed reservations are copied from the sanitized live evidence and conservatively marked no-map. The previous advanced report's property listing actually contains no generic no-map or reusable flags on the fixed reservations. The choice remains precautionary and NOT a stock reproduction. Live dynamic nodes: btabox_rmem has size; crypto has size, alignment and ion,reusable; video_stream has size, alignment, alloc-ranges, ion,reusable and ion,secure. The text listing lacked numeric dynamic values; the archived device tree supplies them (see below), but not allocated bases. Vendor-specific ion,reusable is not the modern generic reusable binding. pstore is mounted in the previous ROM, but that alone establishes neither ramoops nor persistence. No new dynamic reservation or live FDT header reservation has been inferred.

[CI](../.github/workflows/a7-rev05-memory-lab.yml) builds the DTB against the pinned Linux 6.15-rc1 Exynos source and checks exact addresses/sizes, containment, non-overlap, disabled peripherals and inherited core declarations. It also rejects deliberately corrupted DTB copies. The earlier three revision lab DTBs remain unchanged. The workflow publishes validation evidence only, not a flashable file.

Outstanding before physical boot: exact live reservation flags and dynamic/header reservations, bootloader fixups/load addresses, PSCI/clock/GIC/timer behavior, observable console or persistent log transport, and a tested restore procedure. Generic QEMU Linux 6.15 successfully reached RAM-only PID 1, but that does not demonstrate Exynos7885 boot.

## Archive cross-check (2026-12-12)

The separately saved a7_device_tree.tar agrees byte-for-byte with all
14 allowlisted RAM/fixed reg properties. The sanitized reference now
also records the three previous-ROM dynamic allocation requests:
btabox 4 MiB; crypto 32 MiB; video_stream 72 MiB. Both ION nodes use
4 MiB alignment encoded in **two cells**, even though the parent size
width is one cell. Video has alloc-ranges 0x80000000/0x80000000 (a
window covering multiple RAM banks and a hole). These are *requests*,
not the physical addresses actually returned by the legacy allocator.
Do not copy the vendor ION flags or legacy-width alignment directly
into a generic modern reserved-memory binding.

The archive's DTBH selector covers revisions 3–255, not a measurement
of the physical revision. Its chosen initrd interval is
[0x89000000, 0x890cfb6a) in the previous boot. The timer declaration
is 26 MHz with legacy PPI flags 0xff01. These observations do not
establish the new loader's addresses, timer rate or interrupt mode.
The archive is an unpacked DT property tree, so it cannot reveal
the FDT header reservation table.

## 2026-12-17 live FDT header update

The SM-A750F FDT v17 prefix supersedes the earlier unknown header map.
At offset 40 the sole entry reserves [0xe0000000, 0xe0d00000)
(13 MiB), followed by the zero terminator at 56. Structure begins at 72.
The entry lies inside the bank starting at 0xc0000000 and is separate
from the ten fixed nodes, measured ramoops, inferred snapshot and archived
kernel and initrd ranges. Its owner and stability across boots are unknown.
Keep this interval out of candidate load ranges. The current research
DTS does not reproduce this header entry. Check the final handoff DTB
before considering any physical test. Dynamic allocations remain unresolved.
Replay with python3 tools/a7_fdt_reservations.py --self-test.

## Live CMA snapshot, 2026-12-17

The archived JSON remains request-only. Run python3 tools/a7_live_cma.py
for the separate debugfs observation. With 4 KiB pages, video_stream
[0xf0c00000, 0xf5400000) and crypto [0x8fe000000, 0x900000000)
match 104 MiB of the 108 MiB named requests. The separate 20 MiB
cma-2 [0x8fc800000, 0x8fdc00000) has no confirmed owner.
The intervening 4 MiB before crypto are inside memblock reservation 57.
Size alone cannot attribute this interval to btabox_rmem.
Do not hardcode these runtime allocations into the Linux 6.15 DTS.
Memblock entry 6 also matches [0x91200000, 0x92408000) and entry 14
matches the FDT header reservation. Merged entries do not identify owners.

## Masked memsize v1 correlation (same boot)

The first rows are crypto (32 MiB), btabox_rmem (4 MiB, unusable)
and default_CMA (20 MiB). The pinned Samsung mm/memblock.c sorts by
descending physical base before masking the addresses. The reusable
total 126976 KiB matches crypto + video_stream + cma-2, supporting
the default_CMA identification for cma-2. Assuming this sort order
and disjoint allocations, the only fit between the two CMA pools
is [0x8fdc00000, 0x8fe000000). This is a conditional inference for
one boot. The reported zeroes are masked, not measured bases.
Keep dynamic placement for future kernels. See tools/a7_live_cma.py.

## Linux 6.15 dynamic geometry experiment

The separate [dynamic lab DTS](../port/linux-6.15/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte-rev05-dynamic-lab.dts) includes the fixed lab.
It adds 4 MiB for btabox_rmem, 32 MiB for crypto and 72 MiB for video_stream.
The latter two require 4 MiB alignment. Only video_stream is constrained to
[0x80000000, 0x100000000). No observed dynamic address is a reg property.
The pinned kernel at c9639f4bb4a8b307dea059b404d5f0a8b0fe0e4c reads
alignment using dt_root_addr_cells in drivers/of/of_reserved_mem.c.
The two-cell encoding is specific to that implementation.

Use the [build workflow](../.github/workflows/a7-dynamic-lab.yml) or run
python3 tools/check_a7_dynamic_lab.py FIXED.dtb DYNAMIC.dtb after building
both trees. The validator removes the three nodes from a temporary copy
and compares the sorted decompilation against the validated baseline.
It checks declaration geometry only. These nodes do not implement Samsung
ION, CMA reuse, protection of secure video, or driver attachment.
No default CMA pool is added. The observed 13 MiB header reservation,
snapshot ownership and bootloader fixups remain outside this experiment.
Keep both DTBs off the phone.

## Rev05 header reservation lab

The separate [header lab](../port/linux-6.15/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte-rev05-header-lab.dts)
selects A7_REV05_HEADER_LAB before including the dynamic tree. This adds
one /memreserve/ entry for [0xe0000000, 0xe0d00000) before the SoC
declarations. The fixed and dynamic baseline sources leave it off.
The workflow compares the compiled header lab against the dynamic DTB,
checks the recorded kernel, initrd, snapshot, fixed and FDT-sized ranges,
and rejects missing, shifted and shortened reservations.

These intervals describe the previous phone boot. A memreserve entry is
not a no-map directive and cannot prevent the bootloader itself from
overwriting memory. The final loader-modified DTB, actual Image footprint,
initrd and DTB destinations, and the reservation owner remain unknown.
Do not flash or assume the historical addresses will be reused.
