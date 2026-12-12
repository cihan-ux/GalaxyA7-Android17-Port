// SPDX-License-Identifier: GPL-2.0-only
/*
 * Experimental Linux MMIO implementation, explicit object build ONLY.
 * No callers, no probe, no registration, no doorbell. Do not enable.
 */
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/string.h>
#include "exynos7885-acpm-mmio-tx-lab.h"

static unsigned int tx_read_word(void *context, unsigned int view,
				 unsigned int offset)
{
	struct a7_acpm_mmio_tx *tx = context;

	/* The shared descriptor reader checks every offset before calling. */
	(void)view;
	return readl(tx->base + offset);
}

int a7_acpm_mmio_stage_tx(struct a7_acpm_mmio_tx *tx,
	struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected)
{
	struct a7_acpm_rx_observation obs;
	struct a7_acpm_read_plan plan;
	const struct a7_acpm_descriptor_snapshot *s = &obs.snapshot;
	unsigned int word, i, front_offset;

	if (!tx || !owner || !expected || !tx->base)
		return -EINVAL;
	if (tx->state != A7_MMIO_TX_NEW)
		return -EBUSY;
	if (owner->phase != A7_ACPM_OWNER_PREPARED || !owner->generation ||
	    owner->life.state != A7_ACPM_WAIT_PENDING)
		goto fault;
	if (a7_acpm_read_single_rx(tx_read_word, tx, A7_ACPM_SRAM_BYTES,
				    expected, 1U, &obs))
		goto fault;
	if (obs.has_frame || s->layout.polling != 1U ||
	    s->ap_tx_front != s->ap_tx_rear ||
	    s->ap_rx_front != s->ap_rx_rear ||
	    s->ap_tx_front != owner->initial_tx_front ||
	    s->ap_rx_rear != owner->initial_rx_rear ||
	    memcmp(&s->framework, &owner->prepared_framework, sizeof(s->framework)) ||
	    memcmp(&s->pmic_channel, &owner->prepared_channel, sizeof(s->pmic_channel)))
		goto fault;

	word = owner->plan.request.word[0];
	if (owner->life.command_word0 != word ||
	    owner->life.sequence != owner->plan.sequence ||
	    a7_acpm_prepare_s2mpu08_read(&s->framework, &s->pmic_channel,
		A7_ACPM_PMIC_CHANNEL, (word >> 8) & A7_ACPM_TYPE_MASK,
		word & A7_ACPM_REG_MASK, owner->plan.sequence,
		s->ap_tx_front, s->ap_tx_rear, &plan) ||
	    memcmp(&plan, &owner->plan, sizeof(plan)))
		goto fault;

	front_offset = s->pmic_channel.ch.rx_front;
	if ((front_offset & 3U) || front_offset > A7_ACPM_SRAM_BYTES - 4U ||
	    (plan.queue_entry_offset & 3U) ||
	    plan.queue_entry_offset > A7_ACPM_SRAM_BYTES - sizeof(plan.request))
		goto fault;

	/* Once publication begins, any failure is ambiguous. Never retry. */
	tx->state = A7_MMIO_TX_FAULT;
	tx->generation = owner->generation;
	for (i = 0; i < A7_ACPM_NUM_COMMAND_WORDS; i++)
		writel(plan.request.word[i], tx->base + plan.queue_entry_offset + 4U * i);
	wmb();
	/* Read back each payload word before publishing the front index. */
	for (i = 0; i < A7_ACPM_NUM_COMMAND_WORDS; i++)
		if (readl(tx->base + plan.queue_entry_offset + 4U * i) != plan.request.word[i])
			goto fault;
	if (readl(tx->base + front_offset) != s->ap_tx_front ||
	    readl(tx->base + s->pmic_channel.ch.rx_rear) != s->ap_tx_rear ||
	    readl(tx->base + s->pmic_channel.ch.tx_front) != s->ap_rx_front ||
	    readl(tx->base + s->pmic_channel.ch.tx_rear) != s->ap_rx_rear)
		goto fault;
	writel(plan.next_front, tx->base + front_offset);
	wmb();
	if (readl(tx->base + front_offset) != plan.next_front)
		goto fault;

	/* Front visible does NOT mean remote firmware has accepted the request. */
	tx->state = A7_MMIO_TX_STAGED;
	return 0;
fault:
	tx->state = A7_MMIO_TX_FAULT;
	owner->phase = A7_ACPM_OWNER_FAULT;
	return -EIO;
}
