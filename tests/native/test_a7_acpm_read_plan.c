/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "exynos7885-acpm-read-plan-lab.h"


static void check_mock_reply_matching(void)
{
	struct a7_acpm_read_plan request = {0};
	struct a7_acpm_reply_decision decision, previous;
	struct s2mpu08_a7_acpm_frame replies[4] = {{{0}}};
	int rc;

	request.channel_id = 2;
	request.sequence = 7;
	request.request.word[0] = (7U << 16) | 0x14fU;
	/* Queue rear=3, front=2, wrap: indices 3, 0, 1. */
	replies[3].word[0] = (6U << 16) | 0x14fU; /* stale sequence */
	replies[0].word[0] = (7U << 16) | 0x100U; /* wrong PMIC register */
	replies[1].word[0] = request.request.word[0];
	replies[1].word[1] = (0x5aU << A7_ACPM_READ_RESPONSE_VALUE_SHIFT);
	rc = a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 2,
					      &decision);
	assert(rc == 0);
	assert(decision.matched_index == 1);
	assert(decision.next_rear == 0);
	assert(decision.requires_rear_swap == 1);
	assert(decision.would_clear_irq_if_empty == 0);
	assert(decision.firmware_status == 0 && decision.response_value == 0x5aU);
	previous = decision;
	/* Error status must not expose the byte as a valid PMIC result. */
	replies[1].word[1] = (2U << A7_ACPM_READ_RESPONSE_STATUS_SHIFT) |
			     (0xefU << A7_ACPM_READ_RESPONSE_VALUE_SHIFT);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 2,
						&decision) == 0);
	assert(decision.firmware_status == 2);
	assert(decision.response_value == 0);
	previous = decision;
	/*
	 * Bits 15:12 are the PMIC wire channel, distinct from transport
	 * channel 2. A forged reply on another PMIC wire channel must NOT
	 * be accepted merely because type/register/sequence match.
	 */
	replies[1].word[0] = request.request.word[0] | (1U << 12);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 2,
						&decision) == A7_ACPM_REPLY_NOT_FOUND);
	assert(memcmp(&decision, &previous, sizeof(decision)) == 0);
	replies[1].word[0] = request.request.word[0];
	/* Two matching responses cannot be safely attributed to one read. */
	replies[3].word[0] = request.request.word[0];
	replies[3].word[1] = (0x44U << A7_ACPM_READ_RESPONSE_VALUE_SHIFT);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 2,
						&decision) == -1);
	assert(memcmp(&decision, &previous, sizeof(decision)) == 0);
	replies[3].word[0] = (6U << 16) | 0x14fU;
	/* Ignore mismatch and never alter caller's output when no match. */
	replies[1].word[0] = (8U << 16) | 0x14fU;
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 2,
						&decision) == A7_ACPM_REPLY_NOT_FOUND);
	assert(memcmp(&decision, &previous, sizeof(decision)) == 0);
	/* A match at rear is the only entry and would clear an IRQ (not do so). */
	replies[3].word[0] = request.request.word[0];
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 3, 0,
						&decision) == 0);
	assert(decision.matched_index == 3 && decision.next_rear == 0);
	assert(decision.requires_rear_swap == 0);
	assert(decision.would_clear_irq_if_empty == 1);
	previous = decision;
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 0, 0,
						&decision) == A7_ACPM_REPLY_NOT_FOUND);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 4, 0,
						&decision) == -1);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 0, 4,
						&decision) == -1);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 0, 0, 0,
						&decision) == -1);
	assert(a7_acpm_match_s2mpu08_read_reply(&request, replies, 4, 0, 0,
						NULL) == -1);
	assert(a7_acpm_match_s2mpu08_read_reply(NULL, replies, 4, 0, 0,
						&decision) == -1);
	assert(memcmp(&decision, &previous, sizeof(decision)) == 0);
	puts("PASS: simulated ACPM read replies match sequence/type/register; wrong, stale and error responses guarded");
}

static void test_mock_read_lifecycle(void)
{
	struct a7_acpm_read_plan request = {0};
	struct a7_acpm_read_plan wrong;
	struct a7_acpm_read_lifecycle state = {0}, before;
	struct s2mpu08_a7_acpm_frame replies[4] = {{{0}}};

	request.channel_id = 2;
	request.sequence = 7;
	request.request.word[0] = (7U << 16) | 0x14fU;
	request.doorbell_offset = A7_ACPM_DOORBELL_INTGR0_OFFSET;
	request.doorbell_value = 0x40000U;

	/* Restarting an in-flight session must fail without altering state. */
	assert(a7_acpm_begin_read_lifecycle(&request, 0xfffffff0U, 40, &state) == 0);
	before = state;
	assert(a7_acpm_begin_read_lifecycle(&request, 0xfffffff1U, 40, &state) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);

	/* Not-yet-received response at t=5 is 21ms after wraparound. */
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 0, 5) == 0);
	assert(state.state == A7_ACPM_WAIT_PENDING);
	assert(state.last_observed_ms == 5U);
	before = state;
	/* A backwards clock sample is invalid and must not expire this read. */
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 0, 4) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);
	/* A wildly distant sample is also ambiguous: reject, do not expire. */
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 0, 0x80000005U) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);
	replies[0].word[0] = request.request.word[0];
	replies[0].word[1] = (0x55U << A7_ACPM_READ_RESPONSE_VALUE_SHIFT);

	/* Exact timeout boundary wins even if a matching reply is visible. */
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 0x18U) == 0);
	assert(state.state == A7_ACPM_WAIT_EXPIRED);
	assert(state.response_value == 0);
	before = state;
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 0x19U) ==
		A7_ACPM_WAIT_ALREADY_DONE);
	assert(memcmp(&before, &state, sizeof(state)) == 0);

	/* Never reuse sequence 7 while its late reply is unaccounted for. */
	before = state;
	assert(state.quarantined_sequence_low & (1U << 7));
	assert(a7_acpm_begin_read_lifecycle(&request, 100, 20, &state) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);
	/* A new non-quarantined sequence can start. */
	request.sequence = 8;
	request.request.word[0] = (8U << 16) | 0x14fU;
	replies[0].word[0] = request.request.word[0];
	assert(a7_acpm_begin_read_lifecycle(&request, 100, 20, &state) == 0);
	assert(state.quarantined_sequence_low & (1U << 7));
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 105) == 0);
	assert(state.state == A7_ACPM_WAIT_SUCCESS);
	assert(state.last_observed_ms == 105U);
	assert(state.response_value == 0x55U && state.firmware_status == 0);

	/*
	 * Integration regression: two valid-looking replies for one request
	 * must not complete the lifecycle or publish an untrusted value.
	 */
	assert(a7_acpm_begin_read_lifecycle(&request, 150, 20, &state) == 0);
	replies[1].word[0] = request.request.word[0];
	replies[1].word[1] = 0x99U << A7_ACPM_READ_RESPONSE_VALUE_SHIFT;
	before = state;
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 2, 151) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);
	replies[1].word[0] = 0;
	/* A forged PMIC wire-channel bit cannot finish a pending request. */
	replies[0].word[0] = request.request.word[0] | (1U << 12);
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 152) == 0);
	assert(state.state == A7_ACPM_WAIT_PENDING);
	assert(state.response_value == 0);
	/* A corrected single reply can now finish this session. */
	replies[0].word[0] = request.request.word[0];
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 153) == 0);
	assert(state.state == A7_ACPM_WAIT_SUCCESS);
	assert(state.response_value == 0x55U);

	/* Firmware errors must not expose data as successful PMIC reads. */
	assert(a7_acpm_begin_read_lifecycle(&request, 200, 20, &state) == 0);
	replies[0].word[1] = (3U << A7_ACPM_READ_RESPONSE_STATUS_SHIFT) |
			     (0x77U << A7_ACPM_READ_RESPONSE_VALUE_SHIFT);
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 201) == 0);
	assert(state.state == A7_ACPM_WAIT_FIRMWARE_ERR);
	assert(state.firmware_status == 3 && state.response_value == 0);

	/* Stale sequence or wrong register must remain pending. */
	assert(a7_acpm_begin_read_lifecycle(&request, 300, 20, &state) == 0);
	replies[0].word[0] = (7U << 16) | 0x14fU;
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 301) == 0);
	assert(state.state == A7_ACPM_WAIT_PENDING);
	replies[0].word[0] = (8U << 16) | 0x100U;
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 302) == 0);
	assert(state.state == A7_ACPM_WAIT_PENDING);

	/* Wrong request identity and malformed snapshots fail closed. */
	wrong = request;
	wrong.request.word[0] ^= 1U;
	before = state;
	assert(a7_acpm_advance_read_lifecycle(
		&state, &wrong, replies, 4, 0, 1, 303) == -1);
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, NULL, 4, 0, 1, 303) == -1);
	assert(memcmp(&before, &state, sizeof(state)) == 0);
	/* Excessive elapsed time must expire instead of accepting stale data. */
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, replies, 4, 0, 1, 321) == 0);
	assert(state.state == A7_ACPM_WAIT_EXPIRED);
	assert(state.last_observed_ms == 321U);
	assert(state.quarantined_sequence_low & (1U << 8));
	assert(state.quarantined_sequence_low & (1U << 7));
	assert(a7_acpm_begin_read_lifecycle(&request, 500, 20, &state) == -1);
	assert(a7_acpm_begin_read_lifecycle(&request, 500, 0, &state) == -1);
	assert(a7_acpm_begin_read_lifecycle(&request, 500, 60001, &state) == -1);
	/* Also cover high bitmap: sequence 63 times out and cannot be reused. */
	request.sequence = 63;
	request.request.word[0] = (63U << 16) | 0x14fU;
	assert(a7_acpm_begin_read_lifecycle(&request, 700, 1, &state) == 0);
	assert(a7_acpm_advance_read_lifecycle(
		&state, &request, NULL, 0, 0, 0, 701) == 0);
	assert(state.state == A7_ACPM_WAIT_EXPIRED);
	assert(state.quarantined_sequence_high & (1U << 31));
	assert(a7_acpm_begin_read_lifecycle(&request, 800, 10, &state) == -1);
	/* Non-quarantined 32 remains usable while 7, 8 and 63 stay blocked. */
	request.sequence = 32;
	request.request.word[0] = (32U << 16) | 0x14fU;
	assert(a7_acpm_begin_read_lifecycle(&request, 800, 10, &state) == 0);
	assert(state.quarantined_sequence_low & (1U << 7));
	assert(state.quarantined_sequence_low & (1U << 8));
	assert(state.quarantined_sequence_high & (1U << 31));
	puts("PASS: low/high six-bit sequence quarantine, timeout, wrap, late reply and firmware error");
}

static void test_mock_safe_sequence_allocation(void)
{
	struct a7_acpm_read_lifecycle state = {0};
	unsigned int chosen = 0xabcdefU;

	/* Legacy counter wraps 63 -> 1 and starts at 1 after 0. */
	assert(a7_acpm_next_unquarantined_sequence(&state, 0, &chosen) == 0);
	assert(chosen == 1);
	assert(a7_acpm_next_unquarantined_sequence(&state, 63, &chosen) == 0);
	assert(chosen == 1);

	/* Distinct quarantine masks for low 1..31 and high 32..63. */
	state.quarantined_sequence_low = (1U << 7) | (1U << 8);
	assert(a7_acpm_next_unquarantined_sequence(&state, 6, &chosen) == 0);
	assert(chosen == 9);
	state.quarantined_sequence_high = 1U << 31;
	assert(a7_acpm_next_unquarantined_sequence(&state, 62, &chosen) == 0);
	assert(chosen == 1);

	/* No available sequence must not invent a successful transaction. */
	state.quarantined_sequence_low = 0xfffffffeU;
	state.quarantined_sequence_high = 0xffffffffU;
	chosen = 0xabcdefU;
	assert(a7_acpm_next_unquarantined_sequence(&state, 11, &chosen) == -1);
	assert(chosen == 0xabcdefU);
	/* One remaining high-number slot must be discovered after wrap. */
	state.quarantined_sequence_high &= ~(1U << 31);
	assert(a7_acpm_next_unquarantined_sequence(&state, 1, &chosen) == 0);
	assert(chosen == 63);

	/* No allocation while another request remains pending. */
	state.state = A7_ACPM_WAIT_PENDING;
	state.timeout_ms = 10;
	chosen = 0xabcdefU;
	assert(a7_acpm_next_unquarantined_sequence(&state, 0, &chosen) == -1);
	assert(chosen == 0xabcdefU);
	assert(a7_acpm_next_unquarantined_sequence(&state, 64, &chosen) == -1);
	assert(a7_acpm_next_unquarantined_sequence(NULL, 0, &chosen) == -1);
	assert(a7_acpm_next_unquarantined_sequence(&state, 0, NULL) == -1);
	puts("PASS: offline 1..63 ACPM sequence allocator skips quarantine and fails closed on exhaustion");
}

static void test_offline_atomic_read_begin(void)
{
	struct a7_legacy_framework_prefix fw = {0};
	struct a7_legacy_ipc_channel ch = {0};
	struct a7_acpm_read_lifecycle life = {0}, prior_life;
	struct a7_acpm_read_plan plan = {0}, prior_plan;
	unsigned int sequence = 12345U, prior_sequence;
	fw.ipc_channels = 0x900;
	fw.ipc_ap_max = 4;
	ch.id = 2;
	ch.type = A7_ACPM_QUEUE_TYPE;
	ch.ap_poll = 1;
	ch.ch.q_len = 4;
	ch.ch.q_elem_size = 16;
	ch.ch.rx_rear = 0x100;
	ch.ch.rx_front = 0x104;
	ch.ch.tx_rear = 0x108;
	ch.ch.tx_front = 0x10c;
	ch.ch.rx_base = 0x200;
	ch.ch.tx_base = 0x400;
	life.quarantined_sequence_low = (1U << 7) | (1U << 8);

	/* The new session picks 9 after skipped timed-out IDs 7 and 8. */
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 6, 2, 1, 200, 30,
		&life, &plan, &sequence) == 0);
	assert(sequence == 9 && plan.sequence == 9);
	assert(plan.queue_entry_offset == 0x220);
	assert(plan.request.word[0] == ((9U << 16) | 0x14fU));
	assert(life.state == A7_ACPM_WAIT_PENDING);
	assert(life.sequence == 9 && life.start_ms == 200);
	assert(life.quarantined_sequence_low & (1U << 7));
	assert(life.quarantined_sequence_low & (1U << 8));
	prior_life = life;
	prior_plan = plan;
	prior_sequence = sequence;

	/* No overwrite while a request is outstanding. */
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 9, 2, 1, 210, 30,
		&life, &plan, &sequence) == -1);
	assert(memcmp(&prior_life, &life, sizeof(life)) == 0);
	assert(memcmp(&prior_plan, &plan, sizeof(plan)) == 0);
	assert(sequence == prior_sequence);

	/* After expiry, the same sequence becomes quarantined; use 10. */
	assert(a7_acpm_advance_read_lifecycle(
		&life, &plan, NULL, 0, 0, 0, 230) == 0);
	assert(life.state == A7_ACPM_WAIT_EXPIRED);
	assert(life.quarantined_sequence_low & (1U << 9));

	/*
	 * While no session is pending, test real full-ring and invalid-timeout
	 * rejection, not merely rejection because an earlier read is active.
	 * None of the caller-visible outputs may change.
	 */
	prior_life = life;
	prior_plan = plan;
	prior_sequence = sequence;
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 9, 1, 2, 305, 30,
		&life, &plan, &sequence) == -1);
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 9, 2, 1, 305, 0,
		&life, &plan, &sequence) == -1);
	assert(memcmp(&prior_life, &life, sizeof(life)) == 0);
	assert(memcmp(&prior_plan, &plan, sizeof(plan)) == 0);
	assert(sequence == prior_sequence);

	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 9, 2, 1, 300, 30,
		&life, &plan, &sequence) == 0);
	assert(sequence == 10 && life.sequence == 10);
	assert(life.state == A7_ACPM_WAIT_PENDING);
	prior_life = life;
	prior_plan = plan;
	prior_sequence = sequence;
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 10, 2, 1, 305, 30,
		&life, &plan, &sequence) == -1);
	assert(memcmp(&prior_life, &life, sizeof(life)) == 0);
	assert(memcmp(&prior_plan, &plan, sizeof(plan)) == 0);
	assert(sequence == prior_sequence);
	assert(a7_acpm_prepare_begin_s2mpu08_read(
		&fw, &ch, 1, 0x4f, 10, 2, 1, 305, 30,
		&life, NULL, &sequence) == -1);
	puts("PASS: synthetic PMIC read start composes sequence, bounded ring, and lifecycle atomically");
}


static void test_lifecycle_corruption_and_cross_session_clock(void)
{
	struct a7_acpm_read_plan req = {0};
	struct a7_acpm_read_lifecycle life = {0}, previous;
	unsigned int chosen = 0xaabbccddU;

	req.channel_id = A7_ACPM_PMIC_CHANNEL;
	req.sequence = 7;
	req.request.word[0] = (7U << 16) | 0x14fU;
	req.doorbell_offset = A7_ACPM_DOORBELL_INTGR0_OFFSET;
	req.doorbell_value = 0x40000U;

	/* A corrupted state enum may not be treated as a terminal session. */
	life.state = 99;
	previous = life;
	assert(a7_acpm_begin_read_lifecycle(&req, 100, 20, &life) == -1);
	assert(a7_acpm_next_unquarantined_sequence(&life, 0, &chosen) == -1);
	assert(chosen == 0xaabbccddU);
	assert(memcmp(&previous, &life, sizeof(life)) == 0);

	/* A non-empty but timeout-less struct is not fresh/zero-initialized. */
	memset(&life, 0, sizeof(life));
	life.sequence = 7;
	assert(a7_acpm_begin_read_lifecycle(&req, 100, 20, &life) == -1);

	memset(&life, 0, sizeof(life));
	assert(a7_acpm_begin_read_lifecycle(&req, 1000, 20, &life) == 0);
	/* A synthetic reply completing at time 1005. */
	{
		struct s2mpu08_a7_acpm_frame response[2] = {{{0}}};
		response[0].word[0] = req.request.word[0];
		response[0].word[1] = 0x5aU << A7_ACPM_READ_RESPONSE_VALUE_SHIFT;
		assert(a7_acpm_advance_read_lifecycle(
			&life, &req, response, 2, 0, 1, 1005) == 0);
	}
	assert(life.state == A7_ACPM_WAIT_SUCCESS);

	/* Future read identity uses seq=8. Starting before prior completion
	 * or >=2^31ms away violates the fake-clock provenance.
	 */
	req.sequence = 8;
	req.request.word[0] = (8U << 16) | 0x14fU;
	previous = life;
	assert(a7_acpm_begin_read_lifecycle(&req, 1004, 20, &life) == -1);
	assert(a7_acpm_begin_read_lifecycle(
		&req, 1005U + 0x80000000U, 20, &life) == -1);
	assert(memcmp(&previous, &life, sizeof(life)) == 0);
	assert(a7_acpm_begin_read_lifecycle(&req, 1006, 20, &life) == 0);
	assert(life.state == A7_ACPM_WAIT_PENDING);

	/* A malformed pending response must not alter state. */
	life.firmware_status = 3;
	previous = life;
	assert(a7_acpm_advance_read_lifecycle(
		&life, &req, NULL, 0, 0, 0, 1010) == -1);
	assert(memcmp(&previous, &life, sizeof(life)) == 0);

	/* A fake expired state with no quarantine is equally invalid. */
	life.state = A7_ACPM_WAIT_EXPIRED;
	life.firmware_status = 0;
	previous = life;
	assert(a7_acpm_next_unquarantined_sequence(&life, 8, &chosen) == -1);
	assert(memcmp(&previous, &life, sizeof(life)) == 0);
	puts("PASS: invalid ACPM lifecycle state and cross-session clock regressions rejected");
}

static void test_single_observation_dequeue_decision(void)
{
	struct a7_acpm_read_plan req = {0};
	struct a7_acpm_read_lifecycle life = {0}, before;
	struct a7_acpm_reply_decision decision, saved;
	struct s2mpu08_a7_acpm_frame ring[4] = {{{0}}};
	unsigned int has = 99;

	req.channel_id = 2;
	req.sequence = 5;
	req.request.word[0] = (5U << 16) | 0x14fU;
	req.doorbell_offset = A7_ACPM_DOORBELL_INTGR0_OFFSET;
	req.doorbell_value = 0x40000U;
	memset(&decision, 0xa5, sizeof(decision));
	saved = decision;
	assert(a7_acpm_begin_read_lifecycle(&req, 100, 20, &life) == 0);
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 3, 3, 101, &decision, &has) == 0);
	assert(has == 0 && life.state == A7_ACPM_WAIT_PENDING);
	assert(memcmp(&decision, &saved, sizeof(decision)) == 0);

	/* Wrapped queue: stale slot 3, correct response slot 0. */
	ring[0].word[0] = req.request.word[0];
	ring[0].word[1] = 0x71U << A7_ACPM_READ_RESPONSE_VALUE_SHIFT;
	ring[1] = ring[0];
	before = life; has = 99;
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 3, 2, 102, &decision, &has) == -1);
	assert(has == 99 && memcmp(&life, &before, sizeof(life)) == 0);
	assert(memcmp(&decision, &saved, sizeof(decision)) == 0);
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 3, 1, 102, 0, &has) == -1);
	assert(has == 99 && memcmp(&life, &before, sizeof(life)) == 0);
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 3, 1, 102, &decision, &has) == 0);
	assert(has == 1 && life.state == A7_ACPM_WAIT_SUCCESS);
	assert(life.response_value == 0x71 && decision.response_value == 0x71);
	assert(decision.matched_index == 0 && decision.next_rear == 0);
	assert(decision.requires_rear_swap == 1 && !decision.would_clear_irq_if_empty);

	saved = decision; has = 99;
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 3, 1, 103, &decision, &has) ==
		A7_ACPM_WAIT_ALREADY_DONE);
	assert(has == 99 && memcmp(&decision, &saved, sizeof(decision)) == 0);

	req.sequence = 6;
	req.request.word[0] = (6U << 16) | 0x14fU;
	ring[0].word[0] = req.request.word[0];
	ring[0].word[1] = (3U << 24) | (0x71U << 8);
	assert(a7_acpm_begin_read_lifecycle(&req, 110, 20, &life) == 0);
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 0, 1, 111, &decision, &has) == 0);
	assert(has == 1 && life.state == A7_ACPM_WAIT_FIRMWARE_ERR);
	assert(decision.firmware_status == 3 && !decision.response_value);
	assert(!life.response_value && decision.would_clear_irq_if_empty);

	req.sequence = 7;
	req.request.word[0] = (7U << 16) | 0x14fU;
	ring[0].word[0] = req.request.word[0];
	saved = decision;
	assert(a7_acpm_begin_read_lifecycle(&req, 120, 20, &life) == 0);
	assert(a7_acpm_advance_read_with_decision(
		&life, &req, ring, 4, 0, 1, 140, &decision, &has) == 0);
	assert(has == 0 && life.state == A7_ACPM_WAIT_EXPIRED);
	assert(life.quarantined_sequence_low & (1U << 7));
	assert(memcmp(&decision, &saved, sizeof(decision)) == 0);
	puts("PASS: one observation yields lifecycle and dequeue proposal, timeout and duplicate guarded");
}

static void test_serialized_owner(void)
{
	struct a7_legacy_framework_prefix fw = {0};
	struct a7_legacy_ipc_channel ch = {0};
	struct a7_acpm_read_owner owner = {0}, prepared;
	struct a7_acpm_reply_decision result, saved;
	struct s2mpu08_a7_acpm_frame ring[4] = {{{0}}};

	fw.ipc_channels = 0x900; fw.ipc_ap_max = 4;
	ch.id = 2; ch.type = A7_ACPM_QUEUE_TYPE; ch.ap_poll = 1;
	ch.ch.q_len = 4; ch.ch.q_elem_size = 16;
	ch.ch.rx_rear = 0x100; ch.ch.rx_front = 0x104;
	ch.ch.tx_rear = 0x108; ch.ch.tx_front = 0x10c;
	ch.ch.rx_base = 0x200; ch.ch.tx_base = 0x400;
	memset(&result, 0xa5, sizeof(result)); saved = result;
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 3, 3, 3, 2, 100, 20) == -1);
	assert(owner.generation == 0);
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 3, 3, 3, 3, 100, 20) == 0);
	assert(owner.phase == A7_ACPM_OWNER_PREPARED && owner.generation == 1);
	prepared = owner;
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 3, 101) == -1);
	assert(a7_acpm_owner_dispatched(&owner, 0, 1) == -1);
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 3, 3, 3, 3, 101, 20) == -1);
	assert(memcmp(&prepared, &owner, sizeof(owner)) == 0);
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 3, 102) == 0);
	assert(owner.phase == A7_ACPM_OWNER_WAITING);
	ring[3].word[0] = owner.plan.request.word[0];
	ring[3].word[1] = 0x55U << 8;
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 103) == 0);
	assert(owner.phase == A7_ACPM_OWNER_REPLY);
	assert(a7_acpm_owner_finish(&owner, 0, 1, 0, 0, 0, 0, &result) == -1);
	assert(memcmp(&saved, &result, sizeof(result)) == 0);
	assert(a7_acpm_owner_finish(&owner, 1, 1, 0, 0, 0, 0, &result) == 0);
	assert(owner.phase == A7_ACPM_OWNER_IDLE && result.response_value == 0x55);
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 0, 0, 0, 0, 110, 20) == 0);
	assert(owner.generation == 2 && owner.plan.sequence == 2);
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == -1);
	assert(a7_acpm_owner_dispatched(&owner, 2, 0) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT);
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 0, 0, 0, 0, 120, 20) == -1);

	/* Independent synthetic sessions for each failure path. */
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 0, 0, 102) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT);
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 120) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && owner.life.state == A7_ACPM_WAIT_EXPIRED);
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 1, 102) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT);
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	ring[3].word[0] ^= 1U;
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 102) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT);
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	ring[3].word[0] = owner.plan.request.word[0];
	ring[3].word[1] = (2U << 24) | (0x55U << 8);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 102) == 0);
	assert(owner.phase == A7_ACPM_OWNER_REPLY);
	result = saved;
	assert(a7_acpm_owner_finish(&owner, 1, 1, 0, 0, 0, 3, &result) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && memcmp(&saved, &result, sizeof(result)) == 0);
	owner = prepared;
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 102) == 0);
	assert(a7_acpm_owner_finish(&owner, 1, 1, 0, 0, 0, 0, &result) == 0);
	assert(result.firmware_status == 2 && result.response_value == 0);
	puts("PASS: serialized owner rejects stale completion and faults on ambiguous transport");
}

struct mock_tx_trace {
	unsigned int count, fail_at;
	enum a7_acpm_tx_event event[8];
	unsigned int offset[8], value[8];
};

static int mock_tx_sink(void *context, enum a7_acpm_tx_event event,
			unsigned int offset, unsigned int value)
{
	struct mock_tx_trace *trace = context;
	unsigned int i = trace->count++;
	assert(i < 8);
	trace->event[i] = event;
	trace->offset[i] = offset;
	trace->value[i] = value;
	return trace->fail_at == trace->count ? -1 : 0;
}

static void test_ordered_mock_publication(void)
{
	struct a7_legacy_framework_prefix fw = {0};
	struct a7_legacy_ipc_channel ch = {0}, altered;
	struct a7_acpm_read_owner owner = {0}, prepared;
	struct mock_tx_trace trace = {0};
	unsigned int i;

	fw.ipc_channels = 0x900; fw.ipc_ap_max = 4;
	ch.id = 2; ch.type = A7_ACPM_QUEUE_TYPE; ch.ap_poll = 1;
	ch.ch.q_len = 4; ch.ch.q_elem_size = 16;
	ch.ch.rx_rear = 0x100; ch.ch.rx_front = 0x104;
	ch.ch.tx_rear = 0x108; ch.ch.tx_front = 0x10c;
	ch.ch.rx_base = 0x200; ch.ch.tx_base = 0x400;
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f,
				    3, 3, 0, 0, 100, 20) == 0);
	prepared = owner;
	assert(a7_acpm_owner_publish_mock(&owner, 0, &fw, &ch,
		3, 3, 0, 0, mock_tx_sink, &trace) == -1);
	assert(trace.count == 0 && owner.phase == A7_ACPM_OWNER_PREPARED);
	assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
		3, 3, 0, 0, mock_tx_sink, &trace) == 0);
	assert(owner.phase == A7_ACPM_OWNER_WAITING && trace.count == 8);
	for (i = 0; i < 4; i++) {
		assert(trace.event[i] == A7_ACPM_TX_WORD);
		assert(trace.offset[i] == 0x230U + i * 4U);
		assert(trace.value[i] == prepared.plan.request.word[i]);
	}
	assert(trace.event[4] == A7_ACPM_TX_ORDER_PAYLOAD);
	assert(trace.event[5] == A7_ACPM_TX_FRONT && trace.offset[5] == 0x104U);
	assert(trace.value[5] == 0U);
	assert(trace.event[6] == A7_ACPM_TX_ORDER_FRONT);
	assert(trace.event[7] == A7_ACPM_TX_DOORBELL);
	assert(trace.offset[7] == 8U && trace.value[7] == 0x40000U);
	assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
		3, 3, 0, 0, mock_tx_sink, &trace) == -1);
	assert(trace.count == 8);

	/* Fail at every publication event, then prove retry is blocked. */
	for (i = 1; i <= 8; i++) {
		owner = prepared;
		memset(&trace, 0, sizeof(trace));
		trace.fail_at = i;
		assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
			3, 3, 0, 0, mock_tx_sink, &trace) == -1);
		assert(owner.phase == A7_ACPM_OWNER_FAULT && trace.count == i);
		assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
			3, 3, 0, 0, mock_tx_sink, &trace) == -1);
		assert(trace.count == i);
	}

	/* Changed geometry/indices or tampered command: no events emitted. */
	memset(&trace, 0, sizeof(trace)); owner = prepared; altered = ch;
	altered.ch.rx_front = 0x110U;
	assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &altered,
		3, 3, 0, 0, mock_tx_sink, &trace) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && !trace.count);
	owner = prepared;
	assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
		2, 2, 0, 0, mock_tx_sink, &trace) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && !trace.count);
	owner = prepared; owner.plan.request.word[1] = 1U;
	assert(a7_acpm_owner_publish_mock(&owner, 1, &fw, &ch,
		3, 3, 0, 0, mock_tx_sink, &trace) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && !trace.count);
	puts("PASS: ordered mock publication and all eight injected failure stages");
}

struct ack_trace {
	struct a7_acpm_ack_sample state;
	enum a7_acpm_ack_event events[6];
	unsigned int offsets[6], values[6];
	unsigned int calls, reads, fail_at, fail_read, arrival;
};
static int ack_read(void *context, struct a7_acpm_ack_sample *out)
{
	struct ack_trace *a = context;
	a->reads++;
	if (a->reads == a->fail_read)
		return -1;
	*out = a->state;
	return 0;
}
static int ack_sink(void *context, enum a7_acpm_ack_event event,
	unsigned int offset, unsigned int value)
{
	struct ack_trace *a = context;
	unsigned int i = a->calls++;
	assert(i < 6);
	a->events[i] = event; a->offsets[i] = offset; a->values[i] = value;
	if (a->calls == a->fail_at)
		return -1;
	if (event == A7_ACPM_ACK_REAR)
		a->state.rx_rear = value;
	if (event == A7_ACPM_ACK_CLEAR) {
		a->state.status &= ~value;
		if (a->arrival)
			a->state.rx_front = 1;
	}
	if (event == A7_ACPM_ACK_REASSERT)
		a->state.status |= value;
	return 0;
}
static void test_acknowledgement_mock(void)
{
	struct a7_legacy_framework_prefix fw = {0};
	struct a7_legacy_ipc_channel ch = {0};
	struct a7_acpm_read_owner owner = {0}, accepted;
	struct a7_acpm_reply_decision out, saved;
	struct s2mpu08_a7_acpm_frame ring[4] = {{{0}}};
	struct ack_trace trace = {0}, initial;
	unsigned int i;

	fw.ipc_channels = 0x900; fw.ipc_ap_max = 4;
	ch.id = 2; ch.type = A7_ACPM_QUEUE_TYPE; ch.ap_poll = 1;
	ch.ch.q_len = 4; ch.ch.q_elem_size = 16;
	ch.ch.rx_rear = 0x100; ch.ch.rx_front = 0x104;
	ch.ch.tx_rear = 0x108; ch.ch.tx_front = 0x10c;
	ch.ch.rx_base = 0x200; ch.ch.tx_base = 0x400;
	assert(a7_acpm_owner_prepare(&owner, &fw, &ch, 1, 0x4f, 3, 3, 3, 3, 100, 20) == 0);
	assert(a7_acpm_owner_dispatched(&owner, 1, 1) == 0);
	ring[3].word[0] = owner.plan.request.word[0];
	ring[3].word[1] = 0x55U << 8;
	assert(a7_acpm_owner_observe(&owner, 1, ring, 4, 3, 0, 102) == 0);
	accepted = owner;
	trace.state.rx_rear = 3;
	trace.state.status = 4U | 8U; /* unrelated channel must survive */
	trace.state.frame = ring[3];
	initial = trace;
	memset(&out, 0xa5, sizeof(out)); saved = out;
	assert(a7_acpm_owner_ack_mock(&owner, 0, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
	assert(!trace.calls && !trace.reads);
	assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == 0);
	assert(owner.phase == A7_ACPM_OWNER_IDLE && out.response_value == 0x55);
	assert(trace.calls == 5 && trace.reads == 3);
	assert(trace.events[0] == A7_ACPM_ACK_ORDER_READ);
	assert(trace.events[1] == A7_ACPM_ACK_REAR && trace.offsets[1] == 0x108 && trace.values[1] == 0);
	assert(trace.events[2] == A7_ACPM_ACK_ORDER_REAR);
	assert(trace.events[3] == A7_ACPM_ACK_CLEAR && trace.offsets[3] == 0x20 && trace.values[3] == 4);
	assert(trace.events[4] == A7_ACPM_ACK_ORDER_IRQ && trace.state.status == 8);

	for (i = 1; i <= 5; i++) {
		owner = accepted; trace = initial; trace.fail_at = i; out = saved;
		assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
		assert(owner.phase == A7_ACPM_OWNER_FAULT && trace.calls == i);
		assert(memcmp(&out, &saved, sizeof(out)) == 0);
	}
	for (i = 1; i <= 3; i++) {
		owner = accepted; trace = initial; trace.fail_read = i; out = saved;
		assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
		assert(owner.phase == A7_ACPM_OWNER_FAULT && memcmp(&out, &saved, sizeof(out)) == 0);
	}
	owner = accepted; trace = initial; trace.state.frame.word[3] = 1; out = saved;
	assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
	assert(!trace.calls && owner.phase == A7_ACPM_OWNER_FAULT);
	owner = accepted; trace = initial; trace.arrival = 1; out = saved;
	assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && trace.calls == 6);
	assert(trace.events[5] == A7_ACPM_ACK_REASSERT && trace.offsets[5] == 0x1c && trace.values[5] == 4);
	assert(trace.state.status == 12 && memcmp(&out, &saved, sizeof(out)) == 0);
	assert(a7_acpm_owner_ack_mock(&owner, 1, &fw, &ch, ack_read, ack_sink, &trace, &out) == -1);
	assert(trace.calls == 6);
	puts("PASS: mock RX dequeue, IRQ clear/recheck and arrival race");
}

int main(void)
{
	test_acknowledgement_mock();
	test_ordered_mock_publication();
	test_serialized_owner();
	test_single_observation_dequeue_decision();
	test_lifecycle_corruption_and_cross_session_clock();
	test_offline_atomic_read_begin();
	test_mock_safe_sequence_allocation();
	test_mock_read_lifecycle();
	check_mock_reply_matching();
	struct a7_legacy_framework_prefix fw = {0};
	struct a7_legacy_ipc_channel ch = {0};
	struct a7_acpm_read_plan plan, previous;
	unsigned int seq;

	fw.ipc_channels = 0x900;
	fw.ipc_ap_max = 4;
	ch.id = 2;
	ch.type = A7_ACPM_QUEUE_TYPE;
	ch.ap_poll = 1;
	ch.ch.q_len = 4;
	ch.ch.q_elem_size = 16;
	ch.ch.rx_rear = 0x100;
	ch.ch.rx_front = 0x104;
	ch.ch.tx_rear = 0x108;
	ch.ch.tx_front = 0x10c;
	ch.ch.rx_base = 0x200;
	ch.ch.tx_base = 0x400;

	for (seq = 1; seq <= 63; seq++) {
		assert(a7_acpm_prepare_s2mpu08_read(
			       &fw, &ch, 2, 1, 0x4f, seq, 2, 1, &plan) == 0);
		assert(plan.queue_entry_offset == 0x220U);
		assert(plan.next_front == 3);
		assert(plan.channel_id == 2);
		assert(plan.sequence == seq);
		assert(plan.doorbell_offset == 0x08);
		assert(plan.doorbell_value == 0x40000U);
		assert(plan.request.word[0] ==
		       (seq << 16) + 0x14fU);
		assert(plan.request.word[1] == 0U);
	}
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0x00, 1, 3, 1, &plan) == 0);
	assert(plan.queue_entry_offset == 0x230U);
	assert(plan.next_front == 0U);
	assert(plan.request.word[0] == 0x10000U);

	previous = plan;
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 0, 2, 1, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 64, 2, 1, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 1, 0, 0, 1, 2, 1, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 4, 0, 1, 2, 1, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 256, 1, 2, 1, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 1, 2, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 4, 0, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 0, 4, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       NULL, &ch, 2, 0, 0, 1, 0, 0, &plan) == -1);
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 0, 0, NULL) == -1);
	/*
	 * Descriptor ID and requested transport ID must agree: otherwise
	 * the plan could ring the wrong firmware channel's doorbell.
	 */
	ch.id = 3;
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 0, 0, &plan) == -1);
	assert(memcmp(&previous, &plan, sizeof(plan)) == 0);
	ch.id = 2;
	ch.ch.q_elem_size = 20;
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 0, 0, &plan) == -1);
	ch.ch.q_elem_size = 16;
	ch.type = A7_ACPM_BUFFER_TYPE;
	assert(a7_acpm_prepare_s2mpu08_read(
		       &fw, &ch, 2, 0, 0, 1, 0, 0, &plan) == -1);
	ch.type = A7_ACPM_QUEUE_TYPE;
	assert(memcmp(&previous, &plan, sizeof(plan)) == 0);
	puts("PASS: 63 read sequence frames, ring wrap, full queue and invalid offsets in ordinary RAM");
	puts("No memory-mapped IO, firmware, real mailbox send, voltage control or bootability.");
	return 0;
}
