/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef EXYNOS7885_ACPM_PMIC_CLIENT_LAB_H
#define EXYNOS7885_ACPM_PMIC_CLIENT_LAB_H
#include "exynos7885-acpm-read-plan-lab.h"

/*
 * Bridge between regulator byte queries and the single-owner ACPM model.
 * Backend must finish exactly one complete transaction including dequeue.
 * This lab accepts ONLY ordinary-RAM transport. No live backend supplied.
 * Caller owns serialization across the entire multi-register query.
 */
typedef int (*a7_acpm_lab_exchange)(void *context,
	struct a7_acpm_read_owner *owner, unsigned int type, unsigned int reg);

struct a7_acpm_pmic_read_client {
	struct a7_acpm_read_owner owner;
	a7_acpm_lab_exchange exchange;
	void *context;
	unsigned int fault;
};

static inline int a7_acpm_pmic_read_byte(void *context, unsigned int type,
					unsigned int reg)
{
	struct a7_acpm_pmic_read_client *client = context;
	struct a7_acpm_read_owner *owner;
	struct s2mpu08_a7_acpm_frame request;
	unsigned int generation, word;

	/* Only registers required by the two A7 rail queries are allowed. */
	if (!client || client->fault || !client->exchange)
		return -1;
	if (!((type == A7_ACPM_TOP_TYPE && reg == 0U) ||
	      (type == A7_ACPM_PMIC_TYPE &&
	       (reg == 0x2dU || reg == 0x4fU || reg == 0x50U ||
		reg == 0x75U || reg == 0xffU))))
		return -1;
	owner = &client->owner;
	if (owner->phase != A7_ACPM_OWNER_IDLE || owner->generation == ~0U)
		goto fault;
	generation = owner->generation + 1U;
	if (s2mpu08_a7_acpm_pack_read(A7_ACPM_TRANSPORT_CHANNEL, type, reg,
				     &request))
		goto fault;
	if (client->exchange(client->context, owner, type, reg))
		goto fault;
	word = owner->plan.request.word[0];
	if (owner->phase != A7_ACPM_OWNER_IDLE ||
	    owner->generation != generation ||
	    owner->life.state != A7_ACPM_WAIT_SUCCESS ||
	    owner->plan.channel_id != A7_ACPM_TRANSPORT_CHANNEL ||
	    owner->plan.sequence < A7_ACPM_READ_SEQUENCE_MIN ||
	    owner->plan.sequence > A7_ACPM_READ_SEQUENCE_MAX ||
	    owner->life.sequence != owner->plan.sequence ||
	    owner->life.command_word0 != word ||
	    word != (request.word[0] |
		     (owner->plan.sequence << A7_ACPM_READ_SEQUENCE_SHIFT)) ||
	    owner->reply.firmware_status || owner->life.firmware_status ||
	    owner->reply.response_value > 255U ||
	    owner->reply.response_value != owner->life.response_value)
		goto fault;
	return (int)owner->reply.response_value;
fault:
	client->fault = 1U;
	owner->phase = A7_ACPM_OWNER_FAULT;
	return -1;
}
#endif
