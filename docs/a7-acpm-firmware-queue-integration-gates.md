# Exynos7885 ACPM firmware queue: integration gates (not implemented)

Status: **BLOCKED for runtime**. This is a source-backed implementation contract,
not a working Android 17 transport. The A7 mailbox prototype and in-memory
read planner are independently compilable; they do not exchange messages.

## Historical source and ABI inputs

- Old Samsung kernel: `exynos7885-dev/kernel_samsung_exynos7885`
  at `6020dfa8315134187f07ca903c9d2ed7ee0256f5`,
  `drivers/soc/samsung/acpm/acpm_ipc.c` and
  `drivers/soc/samsung/acpm/fw_header/framework.h`.
- Research kernel: `Mollomm1/linux-exynos7885`
  at `c9639f4bb4a8b307dea059b404d5f0a8b0fe0e4c`.
- A7 firmware initdata offset `0x4b80`; expected SRAM window `0x1b000`.
  ACPM PMIC transport channel is **2**; it is *not* the four-bit PMIC
  wire-channel field in the S2MPU08 message.
- AP→APM doorbell: `INTGR0=0x08`, value `BIT(2)<<16`.
  Do not substitute modern GS101 mailbox register addresses.
- Old RX completion logic is sequence-oriented; our offline extra checks
  on echoed PMIC identity and duplicate replies are conservative and must
  be checked against firmware before live use.

## Required controller implementation (all presently missing)

1. **Resource ownership:** identify the real A7 firmware SRAM and mailbox
   resource ranges from verified A7 DTS and boot firmware. Prove they are
   not concurrently owned by an existing ACPM driver. Never map physical
   addresses copied from another Exynos model.
2. **Read-only discovery first:** map with appropriate I/O accessors,
   copy the firmware prefix into a local snapshot, verify bounds and
   descriptor count, and snapshot channel 2's complete 72-byte descriptor.
   Revalidate offsets, queue element size, type, ID and ring indices.
   Avoid direct C struct dereferences of MMIO and torn multiword snapshots.
3. **Concurrency and queue ownership:** establish a per-channel lock
   protecting sequence allocation, TX front updates, RX rear updates,
   outstanding request state and timeout quarantine. Define memory
   ordering between payload writes, queue index publication and the
   doorbell. The offline planner has **no lock or barrier semantics**.
4. **IRQ and polling:** verify APM→AP interrupt direction, status and
   acknowledgement from A7 source and actual hardware evidence. Never
   clear interrupt registers merely because an offline ring scan matched.
   Handle shared IRQs, spurious notifications and multiple replies.
5. **Timeout/recovery:** use kernel monotonic time, ensure no late response
   is confused with a reused six-bit sequence, and define an explicit
   firmware reset/recovery policy. The offline quarantine can exhaust
   all 63 sequence IDs and intentionally has no automatic reset.
6. **Firmware reply contract:** confirm whether firmware echoes PMIC
   command bits 15:0, returns error bits in the assumed position, and
   permits duplicate responses. A synthetic match is not a wire proof.
7. **Power and boot dependencies:** prove regulator/clock availability
   and ordering before any PMIC write. Keep all S2MPU08 voltage-changing
   operations disabled until this evidence exists.

## Stop conditions

Do not add a production DTS compatible, enable a driver by default, register
an active PMIC regulator, or flash a kernel while any gate is unresolved.
Build-only CI may compile a **default-off, unbound** research object. A
successful `.o` or `built-in.a` is not an ACPM transaction or ROM.

## Read-only discovery implemented

The [SRAM probe](a7-acpm-descriptor-snapshot.md) uses the resource shared by all
three A7 board revisions in the October Android 11 release. Its driver and
disabled lab DTB compile under Linux 6.15. Live resource ownership and the
firmware descriptor remain untested. Queue writes, doorbells and regulator
operations still depend on the remaining integration gates above.

## Serialized transaction ownership model (2026-12-04)

The preceding five-object Linux 6.15 Kbuild archive passed
https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/47379603230 .
The read planner now also provides a single-owner state model:
idle -> prepared -> waiting -> reply -> idle. A generation counter rejects
stale software completion events and is never allowed to wrap. A new request
requires empty TX and RX rings. A dispatch failure, unexpected/multiple RX
entries, malformed observation, timeout, or failed dequeue confirmation
latches a fault; no automatic retry or fault-reset API is provided.
A result is published through finish only after synthetic confirmation
of the expected TX/RX indices and empty rings. Firmware errors return
status without a register value. The probe invokes only prepare using its
validated snapshot; no request is published. The native tests cover these
transitions. This is intentionally stricter than the legacy queue protocol;
not evidence that real firmware always responds this way. The caller must
serialize access with a real kernel lock and obtain actual publication,
ordering, IRQ and dequeue evidence. No such transport or recovery is
implemented, and no new DTS or power control is enabled.
