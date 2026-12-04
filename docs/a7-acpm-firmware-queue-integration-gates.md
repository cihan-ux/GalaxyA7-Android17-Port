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

## Source-backed polling-only mailbox acquisition

The ownership-model tests and five-object Kbuild passed in
https://github.com/cihan-ux/GalaxyA7-Android17-Port/actions/runs/47380812061 .
The exact legacy acpm_ipc.h and acpm_ipc.c were inspected at
6020dfa8315134187f07ca903c9d2ed7ee0256f5. Header offsets: INTMR1=0x24,
INTSR1=0x28, INTCR1=0x20. acpm_ipc_set_ch_mode sets the low channel
mask bit for polling (lines 246-249); polling waits on the low channel
status bit (611-612); check_response clears INTCR1 after rear equals
front, then rereads front and regenerates INTGR1 if new data appeared
(363-370). These are source semantics, not a live register trace.
The new startup callback accepts only channel 2, an ACK-aware client,
an already-masked polling bit and no pending channel status. It never
sets or clears a register. The SRAM probe rejects nonpolling descriptors
before claiming the mailbox. These are intentionally restrictive and may
refuse all real hardware until boot firmware ownership is verified.
No interrupt clear or reassert is implemented. The pinned modern
mailbox.c uses client ACK fallback when neither hardware IRQ nor polling
TX done is configured (registration lines 520-525); mbox_client_txdone
advances its software queue, not firmware (195-203). Free changes ACK to
POLL (486-487); do not assume release/reclaim is a valid recovery path.
A runtime completion strategy remains unresolved. CI now runs the existing
real mailbox Kbuild on PR changes and checks legacy polling source.
No DTS enabled, no hardware transaction or ROM produced.

## Kernel-side serialization and monotonic sampling budget

The read-only post-claim idle observation and dry-run planner now execute
under a Linux mutex. ktime_get_ns() measures elapsed time around the whole
sampling and planning attempt; an elapsed time >=150 ms or backwards
sample fails closed. 150 ms is a diagnostic acceptance budget, inspired
by the legacy IPC_TIMEOUT value, not a proven modern transaction timeout
and not a way to interrupt a stalled MMIO read. Any failed observation
latches a local fault; a repeat in the same allocation returns without
reading SRAM. The host harness tests deadline, regressed clock, unchanged
output and balanced lock/unlock paths. It uses stub locks and clock; only
Kbuild verifies the actual kernel APIs. This mutex does not synchronize
firmware, and a failed probe releases its devres allocation, so no claim
is made about persistent hardware quarantine across reprobe. No memory
publication barrier, live polling loop, IRQ acknowledgement, send or
regulator support is added. All device-tree research nodes remain disabled.

## Ordered TX publication rehearsal

All four prior workflows passed at 5e995c8 (integrated ARM64 Kbuild
47383492888). The pinned Samsung acpm_ipc_send_data implementation
was reopened: it copies the four command words, handles indirection,
advances the TX front, records a timestamp, and rings the AP->APM
doorbell. The new direct-read-only rehearsal revalidates the exact
prepared framework/channel and initial indices, reconstructs the read
frame, then emits four payload words, a payload-order boundary, front
publication, a front-order boundary and the doorbell event to an ordinary
RAM test sink. Any nonzero sink return latches a fault; there is no
rollback or automatic resend. The tests inject failure at each of the
eight events and reject tampered frames and stale geometry. No sink is
wired into the platform driver. ORDER events are markers, not Linux
memory barriers; timestamp/indirection, MMIO accessor choice, posted
write ordering, live firmware status and acknowledgement require
separate verification. No physical send or power management is enabled.

## Ordered RX acknowledgement rehearsal

The native C regression step of 47384922338 passed before this change.
The pinned Samsung check_response() implementation (lines 319-381)
copies the matched response, updates RX rear, rereads front, clears
INTCR1 when empty and regenerates INTGR1 if front changed after clear.
The single-owner rehearsal now retains the accepted four-word frame
and checks it again before emitting any dequeue event. Its ordinary-RAM
sink emits read-order, RX rear, rear-order, channel-2 clear and IRQ-order
events; it resamples between dequeue and clear and after clear. A new
entry during clear causes a mock channel-2 reassert and sticky fault.
Other channel bits are not modified. Failure at each normal event and
each read leaves the caller output untouched. A late/new entry is never
consumed as a second reply. No physical backend, CPU/device barrier,
actual IRQ acknowledgement or production binding is implemented. The
next step requires independently validated firmware/clock/ownership
evidence and a real transport adapter; mock success is not runtime proof.

## Shared-RAM end-to-end regression

All four previous workflows passed at 28ee49f4 (integrated Kbuild
47385692088). The new tests/native/test_a7_acpm_end_to_end.c combines
the actual descriptor decoder, read planner, TX event sink, synthetic
firmware, single RX observer and acknowledgement logic against the same
ordinary-RAM SRAM image. The fixture starts at ring index 3 and exercises
70 successive transactions, including six-bit sequence rollover and
a synthetic firmware error. The synthetic firmware reads the actual
queued words rather than returning data directly from the plan. The test
also checks timeout exactly at the deadline and unexpected identity:
neither is acknowledged. Unrelated interrupt bits remain set.
The mock firmware is not the Samsung binary and cannot prove that sequence
reuse is safe on the real device. Ordering events are not actual barriers.
This adds no production DTS, MMIO backend, regulator or flash image.
The next meaningful hardware milestone is to establish the live A7 ACPM
firmware geometry/ownership and board DTS prerequisites before binding
an active transport. Do not infer those from additional mock success.

## Isolated kernel MMIO TX publication stage

The previous regulator/ACPM mock integration and ARM64 objects passed
47396802198 and 47396802244. In the pinned Linux mailbox core, a positive
mbox_send_message result can be only a software queue token; msg_submit
sets active_req only if send_data succeeds. tx_prepare is atomic and
cannot return an error. Do not treat the token or tx_prepare as confirmed
firmware delivery, and do not queue stack-lifetime messages. txdone is
software queue progression, not a PMIC acknowledgement.

The new exynos7885-acpm-mmio-tx-lab.c is an isolated explicit kernel
object (not linked into built-in.a, no callers). It reuses the descriptor
and request validators, requires an empty, matching channel-2 polling
snapshot, recomputes the prepared packet, writes the four payload words
with writel, uses wmb and readback, checks the four ring indices again,
then publishes and reads back TX front. A single-use staged/fault
state prevents automatic retries. A failure after any write is ambiguous:
the owner faults and no rollback is attempted. A staged front is not
a doorbell or a remote acceptance. No real hardware transaction is
permitted, no DT is enabled, and the mock callbacks still must not be
used for MMIO. These ordering operations are an implementation proposal,
not proof of Samsung SRAM visibility or firmware synchronization.
Before integrating this object, establish the synchronous mailbox
notification contract, status/IRQ acknowledgement ownership, real
timeout and lifetime/teardown behavior; then review the complete
transport and physical recovery procedure. No boot or flash artifact.

## Isolated one-shot MMIO notification

The isolated SRAM TX object and the integrated diagnostic archive passed
run 47397472610. The new notification object is also compile-only and
has no callers. It accepts an existing controller-owned MMIO window,
never maps or claims a second mailbox resource, and requires the
single-use staged TX generation and a pending prepared owner. It checks
the four SRAM ring indices, channel 2, polling mode, the source-backed
INTGR0 offset/value, INTMR1 mask and INTSR1 pending bit. It then performs
the proposed ordering barrier and one AP-to-APM doorbell write. It does
not alter interrupt masks, clear pending bits or retry. The status
readback is not a firmware ACK. The owner enters WAITING, not success.

This is a proposed synchronous controller-owner interface, not a
replacement for mailbox-core queue ownership. Mixing it with queued
mailbox requests is forbidden. Controller ownership and exclusive
serialization are caller preconditions, not enforced by a live driver.
Both MMIO objects are explicitly compiled but excluded from the
diagnostic archive. No physical access occurred. Real response polling,
deadline handling, IRQ acknowledgement, teardown and platform binding
remain blocked pending review and independent device evidence.

## Isolated RX polling

All six workflows at 4dd603f succeeded, including isolated notification
compilation in 47397852191. The new RX object takes the same TX/notification
generation and the monotonic start captured before preparation. It checks
the existing lifecycle budget both before and after sampling, polls only
the masked PMIC channel's pending bit, uses the bounded stable descriptor
and single-frame reader, requires completed TX and matching RX indices,
and calls the existing owner matcher with ordinary RAM scratch. The
50–100 us sleep interval is an experimental polling policy, not a
measured firmware timing requirement. The conservative modular millisecond
deadline can expire slightly earlier than the nanosecond budget. A timeout
quarantines the sequence without dequeuing a late frame; invalid state,
allocation failure or clock regression faults the session. No output
byte is published, no IRQ is cleared, no rear pointer is advanced.
The actual RX source is included in a host fake-MMIO C harness with eight
cases, including success, deadline, late reply, wrong identity, unmasked
channel, generation mismatch, allocation failure and clock regression.
CI compiles all three physical-stage objects independently but excludes
them from the linked diagnostic archive. No live mapping, caller, boot
artifact or physical execution was added. Physical IRQ ACK and lifetime/
recovery integration remain unimplemented.

## Isolated physical ACK proposal

All six workflows at 6e16405 passed (RX object and host regression:
47400766400). The new isolated ACK object revalidates the retained
reply, descriptor, transaction generation, TX/RX indices, mask and
pending bit. It shares the original deadline, advances only RX rear,
reads back and checks the empty queue, then clears only channel 2.
If a new single reply appears after clear, the historical reassert
proposal preserves notification and faults the session. A successful
completion publishes a reply decision only after a final idle sample
and deadline check. A failure after a write is ambiguous and does not
roll back or retry. Seven additional host fake-MMIO paths exercise
success, firmware error, changed frame, deadline, generation mismatch,
stuck clear and arrival during clear. Neither real barrier effectiveness
nor asynchronous firmware ownership is proven by these tests.
All four physical-stage objects remain isolated explicit compile
targets, with no driver caller, no live execution or boot image.
Multiple arrivals or unstable descriptor observations fault the session;
recovery is not implemented. Next: review a single-owner transaction
orchestrator, lifetime and teardown, then independently establish
hardware ownership and board prerequisites before any enablement.

## Unbound physical-stage session composition

All six workflows at ee6667b passed; ACK fake-MMIO and ARM64 compile
evidence is in 47401465224. The new session composes the actual five
stages under one sleepable mutex: fresh idle observation, prepare,
SRAM TX publication, synchronous notification, bounded RX and ACK.
Only six TOP/PMIC registers required for the two eMMC rail queries
are admitted. One deadline covers the transaction after acquiring
the mutex. The byte is published only after successful ACK, idle
completion and final time check. Session state retains the sequence,
generation and last verified indices across successful reads.
Any protocol/firmware error faults the session and blocks subsequent
operations without further MMIO. Close serializes with the current
call and invalidates borrowed mappings; it does not drain firmware,
unmap resources, or prove physical recovery. The caller must prevent
new entry before freeing storage. Reinitialization is rejected.
The host harness now exercises 70 full transactions through actual
TX/notify/RX/ACK C with fake readl/writel, plus six failure cases and
close. The fake mutex and barriers do not prove real concurrency or
silicon ordering. Session and physical-stage objects remain explicit
compile targets outside the diagnostic archive. No platform caller,
physical MMIO ownership proof, real firmware response, regulator
registration, production DT or flashable image is introduced.

## Unregistered MMIO-backed regulator read integration

The 70-transaction session harness and ARM64 objects passed in
47403126742. The new query header holds the actual session mutex
across both regulator samples and invokes a lock-held read helper
for each register. There is no second transaction owner and no
recursive locking. The session faults on failed or inconsistent
samples; no output state is published. The separate unregistered
Linux regulator operations expose get_voltage_sel and is_enabled
using a provisional 150 ms per-message timeout, not a batch deadline.
The fake-MMIO test exercises 14 completed reads across LDO2 and
rev0 LDO35, mid-query firmware failure, changed sample, and close.
The new adapter is an explicit ARM64 object only, not a registered
driver. No real PMIC reads/writes, MFD, live transport mapping,
power control, production DTS or Android boot was attempted.
Hardware ownership, lifetime, coupled writes and board support
remain unresolved.
