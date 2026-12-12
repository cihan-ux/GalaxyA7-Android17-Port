// SPDX-License-Identifier: GPL-2.0-only
/*
 * Offline read-only S2MPU08 request planner for pinned Samsung Exynos7885.
 * No MMIO, mailbox API, raw memory pointers, firmware calls or device binding.
 * Real IPC concurrency/timing/ownership and PMIC power control unimplemented.
 */
#include "exynos7885-acpm-read-plan-lab.h"

_Static_assert(sizeof(unsigned int) == 4, "ACPM commands are 32-bit");
_Static_assert(sizeof(struct s2mpu08_a7_acpm_frame) == 16,
	       "PMIC read command uses four 32-bit words");

/*
 * The pinned historical ACPM IPC code puts 1..63 in bits 21:16, then
 * advances the firmware AP TX front and sends (BIT(channel)<<16) to
 * INTGR0=0x08. This function only computes those values in ordinary RAM.
 */
int a7_acpm_prepare_s2mpu08_read(
	const struct a7_legacy_framework_prefix *framework,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int transport_channel,
	unsigned int pmic_type, unsigned int reg, unsigned int seq,
	unsigned int front, unsigned int rear,
	struct a7_acpm_read_plan *out)
{
	struct a7_acpm_queue_layout layout;
	struct s2mpu08_a7_acpm_frame frame;
	struct a7_acpm_read_plan plan;
	unsigned int count, array_offset, next_front, slot_offset;

	if (!framework || !channel || !out ||
	    transport_channel != A7_ACPM_PMIC_CHANNEL ||
	    channel->id != transport_channel ||
	    channel->type != A7_ACPM_QUEUE_TYPE ||
	    seq < A7_ACPM_READ_SEQUENCE_MIN ||
	    seq > A7_ACPM_READ_SEQUENCE_MAX ||
	    a7_acpm_validate_fw_prefix(framework, A7_ACPM_SRAM_BYTES,
					 &array_offset, &count) != 0 ||
	    a7_acpm_validate_pmic_channel(channel, A7_ACPM_SRAM_BYTES,
					   &layout) != 0 ||
	    layout.mlen != sizeof(frame) || front >= layout.qlen ||
	    rear >= layout.qlen)
		return A7_ACPM_READ_PLAN_ERROR;

	/* A nonempty queue must not be overwritten when front+1 == rear. */
	next_front = (front + 1U) % layout.qlen;
	if (next_front == rear)
		return A7_ACPM_READ_PLAN_ERROR;

	if (s2mpu08_a7_acpm_pack_read(transport_channel, pmic_type, reg,
				     &frame) != 0 ||
	    frame.word[0] & (63U << A7_ACPM_READ_SEQUENCE_SHIFT))
		return A7_ACPM_READ_PLAN_ERROR;

	/* The validated queue layout proves all qlen*mlen bytes are in SRAM. */
	slot_offset = layout.ap_tx_base + front * layout.mlen;
	if (slot_offset > A7_ACPM_SRAM_BYTES - sizeof(frame))
		return A7_ACPM_READ_PLAN_ERROR;

	frame.word[0] |= seq << A7_ACPM_READ_SEQUENCE_SHIFT;
	plan.queue_entry_offset = slot_offset;
	plan.next_front = next_front;
	plan.channel_id = transport_channel;
	plan.sequence = seq;
	plan.doorbell_offset = A7_ACPM_DOORBELL_INTGR0_OFFSET;
	plan.doorbell_value = (1U << channel->id) << 16;
	plan.request = frame;
	*out = plan; /* Failure has no partial caller-visible writes. */
	return 0;
}

/*
 * Source-derived simulation of legacy check_response(): compare the six-bit
 * request sequence, then plan its ring dequeue. We additionally require
 * type/register parity to fail closed against stale or unrelated frames.
 * Do not implement firmware IRQ acknowledgement or queue mutation here.
 */
int a7_acpm_match_s2mpu08_read_reply(
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	struct a7_acpm_reply_decision *out)
{
	struct a7_acpm_reply_decision decision;
	unsigned int position, scanned, word, status, match_count = 0;
	const unsigned int seq_mask = 0x3fU << A7_ACPM_READ_SEQUENCE_SHIFT;

	if (!request || !ring || !out || ring_count < 2 ||
	    ring_count > A7_ACPM_SRAM_BYTES / sizeof(*ring) ||
	    rear >= ring_count || front >= ring_count ||
	    request->channel_id != A7_ACPM_PMIC_CHANNEL ||
	    request->sequence < A7_ACPM_READ_SEQUENCE_MIN ||
	    request->sequence > A7_ACPM_READ_SEQUENCE_MAX ||
	    request->request.word[0] !=
		((request->request.word[0] & ~seq_mask) |
		 (request->sequence << A7_ACPM_READ_SEQUENCE_SHIFT)))
		return A7_ACPM_READ_PLAN_ERROR;

	position = rear;
	for (scanned = 0; position != front && scanned < ring_count; scanned++) {
		word = ring[position].word[0];
		if (((word & seq_mask) >> A7_ACPM_READ_SEQUENCE_SHIFT) ==
		    request->sequence &&
		    (word & 0xffffU) == (request->request.word[0] & 0xffffU)) {
			status = (ring[position].word[1] >>
				  A7_ACPM_READ_RESPONSE_STATUS_SHIFT) &
				 A7_ACPM_READ_RESPONSE_BYTE_MASK;
			decision.matched_index = position;
			decision.next_rear = (rear + 1U) % ring_count;
			decision.requires_rear_swap = position != rear;
			decision.would_clear_irq_if_empty =
				decision.next_rear == front;
			decision.firmware_status = status;
			/* An error reply does not supply a trusted PMIC value. */
			decision.response_value = status ? 0 :
				((ring[position].word[1] >>
				  A7_ACPM_READ_RESPONSE_VALUE_SHIFT) &
				 A7_ACPM_READ_RESPONSE_BYTE_MASK);
			/*
			 * A second identical request identity is ambiguous.
			 * Keep scanning before returning a value to the caller.
			 */
			match_count++;
			if (match_count > 1U)
				return A7_ACPM_READ_PLAN_ERROR;
		}
		position = (position + 1U) % ring_count;
	}
	if (match_count == 1U) {
		*out = decision;
		return 0;
	}
	/* Missing matching response, including an empty synthetic queue. */
	return A7_ACPM_REPLY_NOT_FOUND;
}


/*
 * Validate caller-provided session metadata before either reusing it or
 * choosing a sequence. This is not a hardware concurrency primitive.
 * The fresh session is a zero-initialized struct, optionally preloaded
 * with known timed-out sequence quarantine bits.
 */
static int a7_acpm_valid_lifecycle(const struct a7_acpm_read_lifecycle *life)
{
	unsigned int quarantined;

	if (!life || life->state > A7_ACPM_WAIT_EXPIRED ||
	    life->timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS)
		return 0;

	if (!life->timeout_ms)
		return life->state == A7_ACPM_WAIT_PENDING &&
		       life->sequence == 0 && life->command_word0 == 0 &&
		       life->start_ms == 0 && life->last_observed_ms == 0 &&
		       life->firmware_status == 0 && life->response_value == 0;

	if (life->sequence < A7_ACPM_READ_SEQUENCE_MIN ||
	    life->sequence > A7_ACPM_READ_SEQUENCE_MAX ||
	    (life->command_word0 & A7_ACPM_LIFECYCLE_SEQ_MASK) !=
		(life->sequence << A7_ACPM_READ_SEQUENCE_SHIFT) ||
	    (life->last_observed_ms - life->start_ms) >= 0x80000000U)
		return 0;

	quarantined = life->sequence < 32U ?
		(life->quarantined_sequence_low & (1U << life->sequence)) :
		(life->quarantined_sequence_high &
		 (1U << (life->sequence - 32U)));

	switch (life->state) {
	case A7_ACPM_WAIT_PENDING:
		return !life->firmware_status && !life->response_value &&
		       !quarantined;
	case A7_ACPM_WAIT_SUCCESS:
		return !life->firmware_status && !quarantined;
	case A7_ACPM_WAIT_FIRMWARE_ERR:
		return life->firmware_status && !life->response_value &&
		       !quarantined;
	case A7_ACPM_WAIT_EXPIRED:
		return quarantined && !life->firmware_status &&
		       !life->response_value;
	default:
		return 0;
	}
}

/*
 * Pure-memory lifecycle model for request/reply and a synthetic monotonic
 * unsigned 32-bit millisecond clock. No actual firmware timing is asserted.
 */
int a7_acpm_begin_read_lifecycle(
	const struct a7_acpm_read_plan *request,
	unsigned int start_ms, unsigned int timeout_ms,
	struct a7_acpm_read_lifecycle *lifecycle)
{
	struct a7_acpm_read_lifecycle next;
	unsigned int seq_mask = 0x3fU << A7_ACPM_READ_SEQUENCE_SHIFT;

	if (!request || !lifecycle || !a7_acpm_valid_lifecycle(lifecycle) ||
	    !timeout_ms || timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS ||
	    (lifecycle->timeout_ms &&
	     (start_ms - lifecycle->last_observed_ms) >= 0x80000000U) ||
	    request->channel_id != A7_ACPM_PMIC_CHANNEL ||
	    request->sequence < A7_ACPM_READ_SEQUENCE_MIN ||
	    request->sequence > A7_ACPM_READ_SEQUENCE_MAX ||
	    request->doorbell_offset != A7_ACPM_DOORBELL_INTGR0_OFFSET ||
	    request->doorbell_value != (1U << A7_ACPM_PMIC_CHANNEL) << 16 ||
	    ((request->request.word[0] & seq_mask) >>
	     A7_ACPM_READ_SEQUENCE_SHIFT) != request->sequence ||
	    (lifecycle->state == A7_ACPM_WAIT_PENDING &&
	     lifecycle->timeout_ms) ||
	    (request->sequence < 32U ?
	     (lifecycle->quarantined_sequence_low &
	      (1U << request->sequence)) :
	     (lifecycle->quarantined_sequence_high &
	      (1U << (request->sequence - 32U)))))
		return A7_ACPM_READ_PLAN_ERROR;

	next.state = A7_ACPM_WAIT_PENDING;
	next.sequence = request->sequence;
	next.command_word0 = request->request.word[0];
	next.start_ms = start_ms;
	next.last_observed_ms = start_ms;
	next.timeout_ms = timeout_ms;
	next.firmware_status = 0;
	next.response_value = 0;
	next.quarantined_sequence_low = lifecycle->quarantined_sequence_low;
	next.quarantined_sequence_high = lifecycle->quarantined_sequence_high;
	*lifecycle = next;
	return 0;
}

static int a7_acpm_advance_read_internal(
	struct a7_acpm_read_lifecycle *lifecycle,
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *reply_ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	unsigned int observed_ms, struct a7_acpm_reply_decision *decision,
	unsigned int *has_decision)
{
	struct a7_acpm_reply_decision matched;
	unsigned int elapsed, since_last;
	int result;

	if (!lifecycle || !request || !a7_acpm_valid_lifecycle(lifecycle) ||
	    !lifecycle->timeout_ms ||
	    lifecycle->sequence != request->sequence ||
	    lifecycle->command_word0 != request->request.word[0] ||
	    request->channel_id != A7_ACPM_PMIC_CHANNEL)
		return A7_ACPM_READ_PLAN_ERROR;

	if (lifecycle->state != A7_ACPM_WAIT_PENDING)
		return A7_ACPM_WAIT_ALREADY_DONE;

	/*
	 * A backwards sample (or an observation > 2^31ms ahead) is
	 * indistinguishable from wraparound under a naive u32 subtract.
	 * Do not falsely expire the request or trust a reply on that sample.
	 * Both total age and consecutive time increments must remain bounded.
	 */
	since_last = observed_ms - lifecycle->last_observed_ms;
	elapsed = observed_ms - lifecycle->start_ms;
	if (since_last >= 0x80000000U || elapsed >= 0x80000000U)
		return A7_ACPM_READ_PLAN_ERROR;

	if (elapsed >= lifecycle->timeout_ms) {
		lifecycle->last_observed_ms = observed_ms;
		lifecycle->state = A7_ACPM_WAIT_EXPIRED;
		lifecycle->firmware_status = 0;
		lifecycle->response_value = 0;
		/*
		 * A timed-out firmware reply may still arrive. Block this
		 * six-bit sequence instead of aliasing a later PMIC read.
		 */
		if (lifecycle->sequence < 32U)
			lifecycle->quarantined_sequence_low |=
				1U << lifecycle->sequence;
		else
			lifecycle->quarantined_sequence_high |=
				1U << (lifecycle->sequence - 32U);
		if (has_decision)
			*has_decision = 0;
		return 0;
	}

	result = a7_acpm_match_s2mpu08_read_reply(
		request, reply_ring, ring_count, rear, front, &matched);
	if (result == A7_ACPM_REPLY_NOT_FOUND) {
		lifecycle->last_observed_ms = observed_ms;
		if (has_decision)
			*has_decision = 0;
		return 0;
	}
	if (result != 0)
		return A7_ACPM_READ_PLAN_ERROR;

	lifecycle->last_observed_ms = observed_ms;
	lifecycle->firmware_status = matched.firmware_status;
	lifecycle->response_value = matched.firmware_status ?
		0 : matched.response_value;
	lifecycle->state = matched.firmware_status ?
		A7_ACPM_WAIT_FIRMWARE_ERR : A7_ACPM_WAIT_SUCCESS;
	if (decision)
		*decision = matched;
	if (has_decision)
		*has_decision = 1;
	return 0;
}

int a7_acpm_advance_read_lifecycle(
	struct a7_acpm_read_lifecycle *lifecycle,
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *reply_ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	unsigned int observed_ms)
{
	return a7_acpm_advance_read_internal(lifecycle, request, reply_ring,
		ring_count, rear, front, observed_ms, 0, 0);
}

int a7_acpm_advance_read_with_decision(
	struct a7_acpm_read_lifecycle *lifecycle,
	const struct a7_acpm_read_plan *request,
	const struct s2mpu08_a7_acpm_frame *reply_ring,
	unsigned int ring_count, unsigned int rear, unsigned int front,
	unsigned int observed_ms, struct a7_acpm_reply_decision *decision,
	unsigned int *has_decision)
{
	if (!decision || !has_decision)
		return A7_ACPM_READ_PLAN_ERROR;
	return a7_acpm_advance_read_internal(lifecycle, request, reply_ring,
		ring_count, rear, front, observed_ms, decision, has_decision);
}

/*
 * 6-bit sequence allocator for the offline model. Since the real firmware
 * increments a 1..63 counter, this models wraparound but refuses any number
 * that can still alias a timed-out response. Eventually all 63 IDs might
 * be unavailable; in that case fail closed without modifying *out.
 */
int a7_acpm_next_unquarantined_sequence(
	const struct a7_acpm_read_lifecycle *lifecycle,
	unsigned int previous_sequence, unsigned int *next_sequence)
{
	unsigned int candidate, checked, mask;

	if (!lifecycle || !next_sequence ||
	    !a7_acpm_valid_lifecycle(lifecycle) ||
	    previous_sequence > A7_ACPM_READ_SEQUENCE_MAX ||
	    (lifecycle->state == A7_ACPM_WAIT_PENDING &&
	     lifecycle->timeout_ms))
		return A7_ACPM_READ_PLAN_ERROR;

	candidate = previous_sequence;
	for (checked = 0; checked < A7_ACPM_READ_SEQUENCE_MAX; checked++) {
		candidate++;
		if (candidate > A7_ACPM_READ_SEQUENCE_MAX)
			candidate = A7_ACPM_READ_SEQUENCE_MIN;
		mask = candidate < 32U ?
			(lifecycle->quarantined_sequence_low &
			 (1U << candidate)) :
			(lifecycle->quarantined_sequence_high &
			 (1U << (candidate - 32U)));
		if (!mask) {
			*next_sequence = candidate;
			return 0;
		}
	}

	return A7_ACPM_READ_PLAN_ERROR;
}

/*
 * Offline integration boundary: three previously independently tested
 * routines compose in ordinary host memory. No firmware/APM queue write.
 * Mutate outputs only after all validation succeeds.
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
	unsigned int *out_sequence)
{
	struct a7_acpm_read_lifecycle pending;
	struct a7_acpm_read_plan planned;
	unsigned int seq;

	if (!framework || !channel || !lifecycle || !out_plan ||
	    !out_sequence)
		return A7_ACPM_READ_PLAN_ERROR;

	if (a7_acpm_next_unquarantined_sequence(
			lifecycle, previous_sequence, &seq))
		return A7_ACPM_READ_PLAN_ERROR;

	if (a7_acpm_prepare_s2mpu08_read(
			framework, channel, A7_ACPM_PMIC_CHANNEL,
			pmic_type, reg, seq, front, rear, &planned))
		return A7_ACPM_READ_PLAN_ERROR;

	pending = *lifecycle;
	if (a7_acpm_begin_read_lifecycle(
			&planned, start_ms, timeout_ms, &pending))
		return A7_ACPM_READ_PLAN_ERROR;

	*lifecycle = pending;
	*out_plan = planned;
	*out_sequence = seq;
	return 0;
}

/* Higher-level serialized ownership model; all I/O remains external. */
int a7_acpm_owner_prepare(struct a7_acpm_read_owner *owner,
	const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int type, unsigned int reg, unsigned int tx_front,
	unsigned int tx_rear, unsigned int rx_front, unsigned int rx_rear,
	unsigned int now, unsigned int timeout)
{
	struct a7_acpm_read_owner next;
	unsigned int seq;

	if (!owner || !channel || owner->phase != A7_ACPM_OWNER_IDLE ||
	    owner->generation == ~0U ||
	    tx_front != tx_rear || rx_front != rx_rear ||
	    rx_front >= channel->ch.q_len)
		return A7_ACPM_READ_PLAN_ERROR;
	next = *owner;
	if (a7_acpm_prepare_begin_s2mpu08_read(fw, channel, type, reg,
			next.life.sequence, tx_front, tx_rear, now, timeout,
			&next.life, &next.plan, &seq))
		return A7_ACPM_READ_PLAN_ERROR;
	next.generation++;
	next.depth = channel->ch.q_len;
	next.initial_rx_rear = rx_rear;
	next.initial_tx_front = tx_front;
	next.prepared_framework = *fw;
	next.prepared_channel = *channel;
	next.phase = A7_ACPM_OWNER_PREPARED;
	*owner = next;
	return 0;
}

int a7_acpm_owner_dispatched(struct a7_acpm_read_owner *owner,
	unsigned int generation, unsigned int confirmed)
{
	if (!owner || owner->phase != A7_ACPM_OWNER_PREPARED ||
	    owner->generation != generation)
		return A7_ACPM_READ_PLAN_ERROR;
	owner->phase = confirmed == 1U ? A7_ACPM_OWNER_WAITING : A7_ACPM_OWNER_FAULT;
	return confirmed == 1U ? 0 : A7_ACPM_READ_PLAN_ERROR;
}

int a7_acpm_owner_observe(struct a7_acpm_read_owner *owner,
	unsigned int generation, const struct s2mpu08_a7_acpm_frame *ring,
	unsigned int count, unsigned int rear, unsigned int front, unsigned int now)
{
	unsigned int has = 0;
	int ret;

	if (!owner || owner->phase != A7_ACPM_OWNER_WAITING ||
	    owner->generation != generation)
		return A7_ACPM_READ_PLAN_ERROR;
	if (count != owner->depth || count < 2 || rear >= count || front >= count ||
	    rear != owner->initial_rx_rear || !ring || (rear != front && (rear + 1U) % count != front))
		goto fault;
	ret = a7_acpm_advance_read_with_decision(&owner->life, &owner->plan,
		ring, count, rear, front, now, &owner->reply, &has);
	if (ret || owner->life.state == A7_ACPM_WAIT_EXPIRED)
		goto fault;
	if (has) {
		if (owner->reply.matched_index != rear ||
		    owner->reply.next_rear != front ||
		    owner->reply.requires_rear_swap)
			goto fault;
		owner->accepted_frame = ring[rear];
		owner->phase = A7_ACPM_OWNER_REPLY;
	} else if (rear != front) {
		/* Unexpected identity on an exclusively owned ring. */
		goto fault;
	}
	return 0;
fault:
	owner->phase = A7_ACPM_OWNER_FAULT;
	return A7_ACPM_READ_PLAN_ERROR;
}

int a7_acpm_owner_finish(struct a7_acpm_read_owner *owner,
	unsigned int generation, unsigned int confirmed,
	unsigned int tx_front, unsigned int tx_rear,
	unsigned int rx_front, unsigned int rx_rear,
	struct a7_acpm_reply_decision *out)
{
	if (!owner || !out || owner->phase != A7_ACPM_OWNER_REPLY ||
	    owner->generation != generation)
		return A7_ACPM_READ_PLAN_ERROR;
	if (confirmed != 1U || tx_front != tx_rear ||
	    tx_front != owner->plan.next_front || tx_front >= owner->depth ||
	    rx_front != rx_rear || rx_front != owner->reply.next_rear ||
	    rx_front >= owner->depth) {
		owner->phase = A7_ACPM_OWNER_FAULT;
		return A7_ACPM_READ_PLAN_ERROR;
	}
	*out = owner->reply;
	owner->phase = A7_ACPM_OWNER_IDLE;
	return 0;
}

/* All compared firmware/plan structures consist solely of 32-bit words. */
_Static_assert(sizeof(struct a7_legacy_framework_prefix) == 28, "prefix ABI");
_Static_assert(sizeof(struct a7_legacy_ipc_channel) == 72, "channel ABI");
_Static_assert(sizeof(struct a7_acpm_read_plan) == 40, "read plan ABI");

static int a7_acpm_same_object(const void *left, const void *right,
			      unsigned int bytes)
{
	const unsigned char *a = left, *b = right;
	unsigned int i;

	for (i = 0; i < bytes; i++)
		if (a[i] != b[i])
			return 0;
	return 1;
}

/*
 * The historical TX path copies the payload, advances front, then rings
 * the doorbell. This rehearsal adds explicit ordering boundaries for a
 * future backend. It intentionally does not implement that backend.
 */
int a7_acpm_owner_publish_mock(struct a7_acpm_read_owner *owner,
	unsigned int generation,
	const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	unsigned int tx_front, unsigned int tx_rear,
	unsigned int rx_front, unsigned int rx_rear,
	a7_acpm_tx_sink sink, void *context)
{
	struct a7_acpm_read_plan plan;
	unsigned int word, i;

	if (!owner || owner->phase != A7_ACPM_OWNER_PREPARED ||
	    generation != owner->generation)
		return A7_ACPM_READ_PLAN_ERROR;

	if (!fw || !channel || !sink || !context ||
	    !a7_acpm_same_object(fw, &owner->prepared_framework, sizeof(*fw)) ||
	    !a7_acpm_same_object(channel, &owner->prepared_channel, sizeof(*channel)) ||
	    channel->ap_poll != 1U ||
	    tx_front != owner->initial_tx_front || tx_rear != tx_front ||
	    rx_rear != owner->initial_rx_rear || rx_front != rx_rear ||
	    !a7_acpm_valid_lifecycle(&owner->life) ||
	    owner->life.state != A7_ACPM_WAIT_PENDING ||
	    owner->life.sequence != owner->plan.sequence ||
	    owner->life.command_word0 != owner->plan.request.word[0])
		goto fault;

	word = owner->plan.request.word[0];
	if (a7_acpm_prepare_s2mpu08_read(fw, channel, A7_ACPM_PMIC_CHANNEL,
			(word >> 8) & A7_ACPM_TYPE_MASK, word & A7_ACPM_REG_MASK,
			owner->life.sequence, tx_front, tx_rear, &plan) ||
	    !a7_acpm_same_object(&plan, &owner->plan, sizeof(plan)))
		goto fault;

	for (i = 0; i < A7_ACPM_NUM_COMMAND_WORDS; i++)
		if (sink(context, A7_ACPM_TX_WORD, plan.queue_entry_offset + 4U * i,
			 plan.request.word[i]))
			goto fault;

	if (sink(context, A7_ACPM_TX_ORDER_PAYLOAD, 0, 0) ||
	    sink(context, A7_ACPM_TX_FRONT, channel->ch.rx_front, plan.next_front) ||
	    sink(context, A7_ACPM_TX_ORDER_FRONT, 0, 0) ||
	    sink(context, A7_ACPM_TX_DOORBELL, plan.doorbell_offset, plan.doorbell_value))
		goto fault;

	return a7_acpm_owner_dispatched(owner, generation, 1U);
fault:
	owner->phase = A7_ACPM_OWNER_FAULT;
	return A7_ACPM_READ_PLAN_ERROR;
}

/* Source-backed APM -> AP notification registers, not GS101 offsets. */
#define A7_ACPM_RX_CLEAR_OFFSET 0x0020U
#define A7_ACPM_RX_REASSERT_OFFSET 0x001cU

static int a7_ack_tx_idle(const struct a7_acpm_read_owner *owner,
	const struct a7_acpm_ack_sample *s)
{
	return s->tx_front == owner->plan.next_front &&
	       s->tx_rear == s->tx_front && s->tx_front < owner->depth &&
	       s->rx_front < owner->depth && s->rx_rear < owner->depth;
}

int a7_acpm_owner_ack_mock(struct a7_acpm_read_owner *owner,
	unsigned int generation, const struct a7_legacy_framework_prefix *fw,
	const struct a7_legacy_ipc_channel *channel,
	a7_acpm_ack_reader sample, a7_acpm_ack_sink sink, void *context,
	struct a7_acpm_reply_decision *out)
{
	struct a7_acpm_ack_sample s;
	const unsigned int bit = 1U << A7_ACPM_PMIC_CHANNEL;

	if (!owner || owner->phase != A7_ACPM_OWNER_REPLY ||
	    generation != owner->generation)
		return A7_ACPM_READ_PLAN_ERROR;

	if (!fw || !channel || !sample || !sink || !context || !out ||
	    !a7_acpm_same_object(fw, &owner->prepared_framework, sizeof(*fw)) ||
	    !a7_acpm_same_object(channel, &owner->prepared_channel, sizeof(*channel)) ||
	    channel->ap_poll != 1U || owner->depth != channel->ch.q_len ||
	    owner->depth < 2U || owner->reply.requires_rear_swap ||
	    !owner->reply.would_clear_irq_if_empty ||
	    owner->reply.matched_index != owner->initial_rx_rear ||
	    owner->reply.next_rear != (owner->initial_rx_rear + 1U) % owner->depth)
		goto fault;

	if (sample(context, &s) || !a7_ack_tx_idle(owner, &s) ||
	    s.rx_rear != owner->initial_rx_rear ||
	    s.rx_front != owner->reply.next_rear || !(s.status & bit) ||
	    !a7_acpm_same_object(&s.frame, &owner->accepted_frame, sizeof(s.frame)))
		goto fault;

	/* Only consume our validated slot, with no rear swap. */
	if (sink(context, A7_ACPM_ACK_ORDER_READ, 0, 0) ||
	    sink(context, A7_ACPM_ACK_REAR, channel->ch.tx_rear, owner->reply.next_rear) ||
	    sink(context, A7_ACPM_ACK_ORDER_REAR, 0, 0) ||
	    sample(context, &s) || !a7_ack_tx_idle(owner, &s) ||
	    s.rx_rear != owner->reply.next_rear || s.rx_front != s.rx_rear ||
	    !(s.status & bit))
		goto fault;

	if (sink(context, A7_ACPM_ACK_CLEAR, A7_ACPM_RX_CLEAR_OFFSET, bit) ||
	    sink(context, A7_ACPM_ACK_ORDER_IRQ, 0, 0) ||
	    sample(context, &s) || !a7_ack_tx_idle(owner, &s) ||
	    s.rx_rear != owner->reply.next_rear)
		goto fault;

	/* Legacy clear/recheck race: preserve notification, then stop. */
	if (s.rx_front != s.rx_rear) {
		if (sink(context, A7_ACPM_ACK_REASSERT, A7_ACPM_RX_REASSERT_OFFSET, bit))
			goto fault;
		goto fault;
	}
	if (s.status & bit)
		goto fault;

	return a7_acpm_owner_finish(owner, generation, 1U,
		s.tx_front, s.tx_rear, s.rx_front, s.rx_rear, out);
fault:
	owner->phase = A7_ACPM_OWNER_FAULT;
	return A7_ACPM_READ_PLAN_ERROR;
}
