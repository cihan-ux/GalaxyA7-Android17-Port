/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * SM-A750F offline ACPM queue/read-request planner.
 * Never maps SRAM, writes registers or interacts with firmware/hardware.
 */
#ifndef EXYNOS7885_ACPM_READ_PLAN_LAB_H
#define EXYNOS7885_ACPM_READ_PLAN_LAB_H
#include "exynos7885-acpm-sram-abi-lab.h"
#include "s2mpu08-a7-acpm-frame-lab.h"

/* Pinned firmware enum shard_buffer_type: TYPE_QUEUE=1, TYPE_BUFFER=2. */
#define A7_ACPM_QUEUE_TYPE 1U
#define A7_ACPM_BUFFER_TYPE 2U
#define A7_ACPM_READ_SEQUENCE_MIN 1U
#define A7_ACPM_READ_SEQUENCE_MAX 63U
#define A7_ACPM_READ_SEQUENCE_SHIFT 16U
#define A7_ACPM_DOORBELL_INTGR0_OFFSET 0x0008U
#define A7_ACPM_READ_PLAN_ERROR (-1)
#define A7_ACPM_REPLY_NOT_FOUND 1
#define A7_ACPM_READ_RESPONSE_STATUS_SHIFT 24U
#define A7_ACPM_READ_RESPONSE_VALUE_SHIFT 8U
#define A7_ACPM_READ_RESPONSE_BYTE_MASK 0xffU

struct a7_acpm_read_plan {
	unsigned int queue_entry_offset;
	unsigned int next_front;
	unsigned int channel_id;
	unsigned int sequence;
	unsigned int doorbell_offset;
	unsigned int doorbell_value;
	struct s2mpu08_a7_acpm_frame request;
};

/*
 * front/rear/seq are artificial snapshots supplied by the caller.
 * This plans queue offsets ONLY; it does not read or modify actual SRAM.
 * The caller must not use this output for physical I/O.
 */
int a7_acpm_prepare_s2mpu08_read(
	const struct a7_legacy_framework_prefix *framework,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int transport_channel,
	unsigned int pmic_type, unsigned int reg, unsigned int seq,
	unsigned int front, unsigned int rear,
	struct a7_acpm_read_plan *out);
/*
 * Offline match for a simulated reply-ring snapshot, never actual SRAM.
 * A successful match is NOT proof of an actual transaction or firmware ack.
 * The historical reader dequeues a matched slot by moving the rear entry
 * into its place, then increments rear. Only report the intended actions.
 */
struct a7_acpm_reply_decision {
	unsigned int matched_index;
	unsigned int next_rear;
	unsigned int requires_rear_swap;
	unsigned int would_clear_irq_if_empty;
	unsigned int firmware_status;
	unsigned int response_value;
};

/* 0=matching reply in synthetic ring, 1=no match, -1=invalid input. */
int a7_acpm_match_s2mpu08_read_reply(
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	struct a7_acpm_reply_decision *out);

/*
 * A synthetic request lifecycle with explicit caller-supplied time samples.
 * No sleeping, clocks, IRQs, firmware transactions, SRAM access or locks.
 * A time limit is a test policy, NOT a proven Samsung firmware timeout.
 */
#define A7_ACPM_WAIT_TIMEOUT_MAX_MS 60000U
#define A7_ACPM_WAIT_PENDING       0U
#define A7_ACPM_WAIT_SUCCESS       1U
#define A7_ACPM_WAIT_FIRMWARE_ERR  2U
#define A7_ACPM_WAIT_EXPIRED       3U
#define A7_ACPM_WAIT_ALREADY_DONE  1
/* The six-bit request sequence lives in command bits 21:16. */
#define A7_ACPM_LIFECYCLE_SEQ_MASK (63U << A7_ACPM_READ_SEQUENCE_SHIFT)


struct a7_acpm_read_lifecycle {
	unsigned int state;
	unsigned int sequence;
	unsigned int command_word0;
	unsigned int start_ms;
	unsigned int last_observed_ms;
	unsigned int timeout_ms;
	unsigned int firmware_status;
	unsigned int response_value;
	/* Block expired sequences until externally verified firmware drain. */
	unsigned int quarantined_sequence_low;
	unsigned int quarantined_sequence_high;
};

/*
 * Zero-initialize before the first begin. A pending request cannot be
 * replaced. A terminal request can restart only with a non-quarantined
 * sequence. A previously completed lifecycle cannot be restarted with a
 * regressed or ambiguous caller-supplied clock. Corrupted/unknown state
 * values are rejected. No unverified quarantine-clearing API is provided.
 */
int a7_acpm_begin_read_lifecycle(
	const struct a7_acpm_read_plan *request,
	unsigned int start_ms, unsigned int timeout_ms,
	struct a7_acpm_read_lifecycle *lifecycle);

/*
 * Advance from a synthetic RX snapshot at a caller-supplied u32 timestamp.
 * Elapsed time is evaluated modulo 2^32, with a <=60s timeout budget.
 * Backward or otherwise ambiguous timestamps are REJECTED without changing
 * state. Both consecutive and total age must be <2^31ms. Caller supplies
 * samples; this is not a real hardware monotonic time source.
 * Once timed out or completed, a delayed/stale reply cannot change state.
 *
 * Return 0 for a valid update (including still pending);
 * 1 for an already terminal state; -1 for invalid input.
 */
int a7_acpm_advance_read_lifecycle(
	struct a7_acpm_read_lifecycle *lifecycle,
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *reply_ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	unsigned int observed_ms);

/*
 * Return the dequeue proposal from the SAME synthetic ring match that
 * advances the lifecycle, not a second scan. Output objects must be
 * distinct and caller-owned; external serialization is required.
 * On return 0, has_decision is 1 for a matched reply (including firmware
 * error), otherwise 0 for pending/expired; in the latter case decision
 * remains untouched. On error or already-done both outputs are untouched.
 * This does not consume a queue entry or acknowledge any interrupt.
 */
int a7_acpm_advance_read_with_decision(
	struct a7_acpm_read_lifecycle *lifecycle,
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *reply_ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	unsigned int observed_ms, struct a7_acpm_reply_decision *decision,
	unsigned int *has_decision);

/*
 * Synthetic 1..63 sequence allocator, skipping timed-out IDs.
 * Returns 0 and next sequence, -1 when invalid, pending or exhausted.
 * It never clears quarantine and never modifies the request or firmware.
 */
int a7_acpm_next_unquarantined_sequence(
	const struct a7_acpm_read_lifecycle *lifecycle,
	unsigned int previous_sequence, unsigned int *next_sequence);

/*
 * Atomically plan (in caller RAM only) a sequential synthetic PMIC read:
 * choose a non-quarantined 1..63 sequence, check ring capacity/board
 * geometry, then start a bounded lifecycle. On ANY failure none of the
 * caller-visible output plan, sequence or lifecycle objects change.
 *
 * No MMIO, mailbox/SRAM write, firmware lock, physical PMIC I/O or kernel
 * driver registration is implemented by this research-only composition.
 */
int a7_acpm_prepare_begin_s2mpu08_read(
	const struct a7_legacy_framework_prefix *framework,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int pmic_type, unsigned int reg,
	unsigned int previous_sequence,
	unsigned int front, unsigned int rear,
	unsigned int start_ms, unsigned int timeout_ms,
	struct a7_acpm_read_lifecycle *lifecycle,
	struct a7_acpm_read_plan *out_plan,
	unsigned int *out_sequence);

/*
 * Serialized single-owner transaction MODEL. Caller must hold its own lock
 * and supply observations from ordinary RAM. No live transport or reset.
 * Initialize to zero only for a fresh, independently established session.
 * A fault is sticky: no retry or reset API until firmware recovery is proven.
 */
#define A7_ACPM_OWNER_IDLE       0U
#define A7_ACPM_OWNER_PREPARED   1U
#define A7_ACPM_OWNER_WAITING    2U
#define A7_ACPM_OWNER_REPLY      3U
#define A7_ACPM_OWNER_FAULT      4U

struct a7_acpm_read_owner {
	unsigned int phase;
	unsigned int generation;
	unsigned int depth;
	unsigned int initial_rx_rear;
	unsigned int initial_tx_front;
	struct a7_legacy_framework_prefix prepared_framework;
	struct a7_legacy_ipc_channel prepared_channel;
	struct a7_acpm_read_lifecycle life;
	struct a7_acpm_read_plan plan;
	struct a7_acpm_reply_decision reply;
	struct s2mpu08_a7_acpm_frame accepted_frame;
};

int a7_acpm_owner_prepare(struct a7_acpm_read_owner *owner,
	const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int type, unsigned int reg, unsigned int tx_front,
	unsigned int tx_rear, unsigned int rx_front, unsigned int rx_rear,
	unsigned int now, unsigned int timeout);

/* A failed/ambiguous publication faults the session; no automatic retry. */
int a7_acpm_owner_dispatched(struct a7_acpm_read_owner *owner,
	unsigned int generation, unsigned int confirmed);

/* Accept only a single reply on an exclusively owned, initially empty ring. */
int a7_acpm_owner_observe(struct a7_acpm_read_owner *owner,
	unsigned int generation, const struct s2mpu08_a7_acpm_frame *ring,
	unsigned int count, unsigned int rear, unsigned int front, unsigned int now);

/*
 * Publish a result only after caller confirms dequeue AND empty TX/RX
 * observations. The confirmation is a synthetic input, not hardware proof.
 * A failed confirmation faults the session without publishing output.
 */
int a7_acpm_owner_finish(struct a7_acpm_read_owner *owner,
	unsigned int generation, unsigned int confirmed,
	unsigned int tx_front, unsigned int tx_rear,
	unsigned int rx_front, unsigned int rx_rear,
	struct a7_acpm_reply_decision *out);

/*
 * Ordered publication rehearsal, with a caller-owned ordinary-RAM sink.
 * Never supply an MMIO sink. ORDER events mark required future barriers;
 * they are not actual CPU/device memory barriers. The caller serializes
 * the session and supplies fresh stable descriptor/index observations.
 * Nonzero sink return means ambiguous publication: latch a fault, never
 * retry or roll back. Zero means the mock accepted the event, not firmware
 * acknowledgement. No output is produced for invalid/stale generations.
 */
enum a7_acpm_tx_event {
	A7_ACPM_TX_WORD,
	A7_ACPM_TX_ORDER_PAYLOAD,
	A7_ACPM_TX_FRONT,
	A7_ACPM_TX_ORDER_FRONT,
	A7_ACPM_TX_DOORBELL
};

typedef int (*a7_acpm_tx_sink)(void *context, enum a7_acpm_tx_event event,
	unsigned int offset, unsigned int value);

int a7_acpm_owner_publish_mock(struct a7_acpm_read_owner *owner,
	unsigned int generation,
	const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int tx_front, unsigned int tx_rear,
	unsigned int rx_front, unsigned int rx_rear,
	a7_acpm_tx_sink sink, void *context);

/* Read-only snapshots of mock transport state; no physical registers. */
struct a7_acpm_ack_sample {
	unsigned int tx_front, tx_rear, rx_front, rx_rear;
	unsigned int status;
	struct s2mpu08_a7_acpm_frame frame;
};
enum a7_acpm_ack_event {
	A7_ACPM_ACK_ORDER_READ,
	A7_ACPM_ACK_REAR,
	A7_ACPM_ACK_ORDER_REAR,
	A7_ACPM_ACK_CLEAR,
	A7_ACPM_ACK_REASSERT,
	A7_ACPM_ACK_ORDER_IRQ
};
typedef int (*a7_acpm_ack_sink)(void *context, enum a7_acpm_ack_event event,
	unsigned int offset, unsigned int value);
typedef int (*a7_acpm_ack_reader)(void *context, struct a7_acpm_ack_sample *out);

/*
 * Rehearse single-reply dequeue and interrupt acknowledgement in ordinary
 * RAM. Samples must be fresh and geometry unchanged from prepare; caller
 * owns serialization and must not supply a hardware backend. ORDER events
 * are requirements markers, not memory barriers. A reply arriving during
 * clear is reasserted in the model and faults this single-owner session.
 * Failed/ambiguous events never publish the result or allow automatic retry.
 */
int a7_acpm_owner_ack_mock(struct a7_acpm_read_owner *owner,
	unsigned int generation, const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	a7_acpm_ack_reader sample, a7_acpm_ack_sink sink, void *context,
	struct a7_acpm_reply_decision *out);

#endif
