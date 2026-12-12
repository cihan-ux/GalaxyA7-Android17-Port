// SPDX-License-Identifier: GPL-2.0-only
/* Compile-only physical ACK proposal, never bound to a device. */
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/string.h>
#include "exynos7885-acpm-mmio-ack-lab.h"

#define A7_ACK_INTGR1 0x1cU
#define A7_ACK_INTCR1 0x20U
#define A7_ACK_INTMR1 0x24U
#define A7_ACK_INTSR1 0x28U
#define A7_ACK_BIT (1U << A7_ACPM_PMIC_CHANNEL)
#define A7_ACK_NS_PER_MS 1000000ULL

static unsigned int ack_mmio_read_word(void *context, unsigned int view,
				       unsigned int offset)
{
	const struct a7_acpm_mmio_tx *tx = context;

	(void)view;
	return readl(tx->base + offset);
}

static int ack_deadline(const struct a7_acpm_read_owner *owner, u64 start_ns,
			u64 *last)
{
	u64 now = ktime_get_ns();

	if (now < *last || now < start_ns)
		return -EIO;
	*last = now;
	if (now - start_ns >= (u64)owner->life.timeout_ms * A7_ACK_NS_PER_MS ||
	    (unsigned int)div_u64(now, A7_ACK_NS_PER_MS) -
	    owner->life.start_ms >= owner->life.timeout_ms)
		return -ETIMEDOUT;
	return 0;
}

static int ack_tx_idle(const struct a7_acpm_read_owner *owner,
		       const struct a7_acpm_descriptor_snapshot *s)
{
	return s->ap_tx_front == owner->plan.next_front &&
	       s->ap_tx_rear == s->ap_tx_front &&
	       s->ap_tx_front < owner->depth;
}

int a7_acpm_mmio_ack_reply(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected, u64 start_ns,
	struct a7_acpm_reply_decision *out)
{
	struct a7_acpm_rx_observation obs;
	const struct a7_acpm_descriptor_snapshot *s = &obs.snapshot;
	unsigned int rear_offset, next;
	u64 last;
	int ret = -EIO;

	if (!notify || !tx || !owner || !expected || !out ||
	    !notify->regs || !tx->base)
		return -EINVAL;
	if (notify->state != A7_NOTIFY_SENT || tx->state != A7_MMIO_TX_STAGED ||
	    owner->phase != A7_ACPM_OWNER_REPLY || !owner->generation ||
	    notify->generation != owner->generation ||
	    tx->generation != owner->generation ||
	    owner->plan.channel_id != A7_ACPM_PMIC_CHANNEL ||
	    (owner->life.state != A7_ACPM_WAIT_SUCCESS &&
	     owner->life.state != A7_ACPM_WAIT_FIRMWARE_ERR) ||
	    !owner->life.timeout_ms || owner->life.timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS ||
	    (unsigned int)div_u64(start_ns, A7_ACK_NS_PER_MS) != owner->life.start_ms ||
	    owner->life.last_observed_ms - owner->life.start_ms >= owner->life.timeout_ms ||
	    owner->depth < 2U || owner->depth != expected->layout.qlen ||
	    owner->initial_rx_rear >= owner->depth ||
	    expected->layout.polling != 1U ||
	    owner->reply.requires_rear_swap || !owner->reply.would_clear_irq_if_empty ||
	    owner->reply.matched_index != owner->initial_rx_rear ||
	    memcmp(&expected->framework, &owner->prepared_framework, sizeof(expected->framework)) ||
	    memcmp(&expected->pmic_channel, &owner->prepared_channel, sizeof(expected->pmic_channel)))
		goto fault;
	next = (owner->initial_rx_rear + 1U) % owner->depth;
	if (owner->reply.next_rear != next ||
	    owner->reply.firmware_status != owner->life.firmware_status ||
	    owner->reply.response_value != owner->life.response_value)
		goto fault;
	rear_offset = expected->pmic_channel.ch.tx_rear;
	if (rear_offset & 3U || rear_offset > A7_ACPM_SRAM_BYTES - 4U)
		goto fault;
	/* Floor of the last accepted millisecond, never earlier than start. */
	last = start_ns + (u64)(owner->life.last_observed_ms -
		owner->life.start_ms) * A7_ACK_NS_PER_MS;
	if (last > start_ns)
		last -= A7_ACK_NS_PER_MS - 1U;
	ret = ack_deadline(owner, start_ns, &last);
	if (ret)
		goto fault;
	ret = -EIO;
	if (a7_acpm_read_single_rx(ack_mmio_read_word, (void *)tx,
		A7_ACPM_SRAM_BYTES, expected, 0U, &obs) ||
	    !obs.has_frame || !ack_tx_idle(owner, s) ||
	    s->ap_rx_rear != owner->initial_rx_rear ||
	    s->ap_rx_front != next ||
	    memcmp(obs.frame, owner->accepted_frame.word, sizeof(obs.frame)) ||
	    !(readl(notify->regs + A7_ACK_INTMR1) & A7_ACK_BIT) ||
	    !(readl(notify->regs + A7_ACK_INTSR1) & A7_ACK_BIT))
		goto fault;
	ret = ack_deadline(owner, start_ns, &last);
	if (ret)
		goto fault;

	/* Proposed ordering only: the remote firmware cannot be locked by AP. */
	notify->state = A7_NOTIFY_FAULT;
	mb();
	writel(next, tx->base + rear_offset);
	wmb();
	if (readl(tx->base + rear_offset) != next)
		goto io_fault;
	if (a7_acpm_read_single_rx(ack_mmio_read_word, (void *)tx,
		A7_ACPM_SRAM_BYTES, expected, 1U, &obs) ||
	    !ack_tx_idle(owner, s) || s->ap_rx_rear != next ||
	    s->ap_rx_front != next ||
	    !(readl(notify->regs + A7_ACK_INTMR1) & A7_ACK_BIT) ||
	    !(readl(notify->regs + A7_ACK_INTSR1) & A7_ACK_BIT))
		goto io_fault;
	ret = ack_deadline(owner, start_ns, &last);
	if (ret)
		goto fault;

	/* Clear only channel 2; never write a sampled status word back. */
	writel(A7_ACK_BIT, notify->regs + A7_ACK_INTCR1);
	wmb();
	(void)readl(notify->regs + A7_ACK_INTSR1);
	if (a7_acpm_read_single_rx(ack_mmio_read_word, (void *)tx,
		A7_ACPM_SRAM_BYTES, expected, 0U, &obs) ||
	    !ack_tx_idle(owner, s) || s->ap_rx_rear != next ||
	    !(readl(notify->regs + A7_ACK_INTMR1) & A7_ACK_BIT))
		goto io_fault;
	/* Historical clear/recheck race: preserve a new single reply, then fault. */
	if (s->ap_rx_front != s->ap_rx_rear) {
		writel(A7_ACK_BIT, notify->regs + A7_ACK_INTGR1);
		wmb();
		(void)readl(notify->regs + A7_ACK_INTSR1);
		goto io_fault;
	}
	if (readl(notify->regs + A7_ACK_INTSR1) & A7_ACK_BIT)
		goto io_fault;
	ret = ack_deadline(owner, start_ns, &last);
	if (ret)
		goto fault;
	if (a7_acpm_owner_finish(owner, owner->generation, 1U,
		s->ap_tx_front, s->ap_tx_rear, s->ap_rx_front, s->ap_rx_rear, out))
		goto io_fault;
	notify->state = A7_NOTIFY_ACKED;
	return 0;
io_fault:
	ret = -EIO;
fault:
	notify->state = A7_NOTIFY_FAULT;
	owner->phase = A7_ACPM_OWNER_FAULT;
	return ret;
}
