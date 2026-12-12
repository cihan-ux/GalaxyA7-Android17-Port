# Galaxy A7 2018 ACPM channel-2 descriptor snapshot (read-only lab)

The native-test API `a7_acpm_snapshot_pmic_descriptor()` consumes two separate
caller-owned ordinary-RAM buffers of exactly `0x1b000` bytes. The platform
probe uses the same decoder through an aligned 32-bit reader callback.

The decoder reads the historical firmware prefix at offset `0x4b80`,
validates channel array bounds, decodes the 72-byte channel 2 descriptor
using little-endian words, and requires `TYPE_QUEUE=1`, a 16-byte ring
entry, matching descriptor ID 2 and valid queue geometry. It resolves the
four indirect queue indices, checks each is below `qlen`, and refuses a
result if either observation differs in the prefix, descriptor or indices.
Outputs are not modified on error.

The decoder now also rejects **otherwise in-bounds but overlapping** SRAM
regions: the firmware prefix, full channel-descriptor array, both queue
payload buffers, and all four indirect queue-index words must occupy distinct
non-overlapping ranges. Native C tests intentionally construct aliasing ring
buffers, duplicate indices, descriptors overlaid by queues, and a descriptor
array overlapping the firmware prefix. This is a defensive offline ownership
check, **not** evidence of the actual firmware's memory map.

Matching observations do not establish an atomic firmware snapshot. A real
transport still requires a verified firmware reply contract, per-channel
locking and barriers, IRQ semantics, and a firmware coordination mechanism.

## A7 Linux 6.15 platform probe

All three device trees from the [October Android 11 release](a2l5e0x1-working-lineage18-baseline.md)
expose the same physical SRAM window, `0x02052000` through `0x0206cfff`.
The new platform probe claims only that memory resource with
`devm_ioremap_resource()`. The callback reads the firmware prefix, the
channel-2 descriptor and four validated queue indices using `readl()`. A
successful read logs the queue depth and entry size. An invalid or unstable
descriptor returns `-EIO`. The probe does not read queue payloads or map
the mailbox. It does not send firmware commands, change SRAM, register an
IRQ or control regulators.

The [Kbuild patch](../port/linux-6.15/acpm-sram-probe-kbuild.patch) defaults
off. The [A7 lab DTS](../port/linux-6.15/arch/arm64/boot/dts/exynos/exynos7885-a7y18lte-acpm-sram-lab.dts)
leaves its SRAM node disabled. In a temporary checkout of Linux 6.15
`c9639f4bb4a8b307dea059b404d5f0a8b0fe0e4c`, apply the patch and copy the
probe C file, descriptor and ABI C/header pairs, and both A7 DTS files to
their matching kernel paths. After `defconfig`, explicitly opt in with
`scripts/config --enable EXYNOS7885_ACPM_SRAM_PROBE` and run `olddefconfig`.
The targeted AArch64 Kbuild invocation with
`drivers/firmware/samsung/built-in.a exynos/exynos7885-a7y18lte-acpm-sram-lab.dtb`
compiled both outputs. The compiled DTS matched the A7 and left the node
disabled. Physical ownership and probe behavior remain untested.

Native C tests cover inconsistent observations, invalid firmware pointers,
descriptor length/type/ID, queue bounds, queue index range, unchanged output
on errors and the exact aligned read set used by the callback. Source audit
keeps MMIO out of the decoder. These checks leave live firmware and
S2MPU08 voltage control untested.

See [firmware integration gates](a7-acpm-firmware-queue-integration-gates.md).

## Bounded single-response observation (read-only)

The previous mailbox and five-object ARM64 builds passed CI runs
47381845227 and 47381845268. The new a7_acpm_read_single_rx helper
samples a fresh descriptor, requires previously accepted geometry and
polling mode, and supports only empty or one-entry RX rings. It samples
the four payload words twice and revalidates the complete descriptor and
indices afterward. Idle-only mode rejects nonempty RX before reading any
payload; the actual platform acquisition uses only this mode, replacing
its former single post-claim descriptor observation. No runtime
transaction invokes payload mode yet. The ordinary-RAM test harness covers
wraparound, torn payload, changed geometry, more than one entry, movement
after payload reads, unchanged failure outputs and idle-only refusal.
Regular unittest discovery and integrated Kbuild CI execute this C test.
Matching observations cannot exclude ABA changes or establish firmware
ownership or memory ordering. No IRQ clear, RX dequeue, transmission,
PMIC write or DTS activation has been added. The next runtime step needs
an independently validated transport, including real locking and ordering.
