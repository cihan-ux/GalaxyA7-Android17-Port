// SPDX-License-Identifier: GPL-2.0-only
/* Experimental isolated RX polling object; no caller or live binding. */
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/slab.h>
#include <linux/string.h>
#include "exynos7885-acpm-mmio-rx-lab.h"

#define A7_RX_INTMR1 0x24U
#define A7_RX_INTSR1 0x28U
#define A7_RX_BIT (1U << A7_ACPM_PMIC_CHANNEL)
#define A7_RX_NS_PER_MS 1000000ULL

static unsigned int rx_read_word(void *context, unsigned int view,
				 unsigned int offset)
{
	const struct a7_acpm_mmio_tx *tx = context;

	(void)view;
	return readl(tx->base + offset);
}

static unsigned int rx_ms(u64 ns)
{
	return (unsigned int)div_u64(ns, A7_RX_NS_PER_MS);
}

int a7_acpm_mmio_wait_reply(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected, u64 start_ns)
{
	struct s2mpu08_a7_acpm_frame *ring = NULL;
	struct a7_acpm_rx_observation obs;
	const struct a7_acpm_descriptor_snapshot *s = &obs.snapshot;
	u64 now, last, budget;
	unsigned int rear, i;
	int ret = -EIO;

	if (!notify || !tx || !owner || !expected || !notify->regs || !tx->base)
		return -EINVAL;
	if (notify->state != A7_NOTIFY_SENT || tx->state != A7_MMIO_TX_STAGED ||
	    owner->phase != A7_ACPM_OWNER_WAITING ||
	    owner->life.state != A7_ACPM_WAIT_PENDING ||
	    !owner->generation || notify->generation != owner->generation ||
	    tx->generation != owner->generation ||
	    owner->plan.channel_id != A7_ACPM_PMIC_CHANNEL ||
	    !owner->life.timeout_ms || owner->life.timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS ||
	    rx_ms(start_ns) != owner->life.start_ms ||
	    expected->layout.polling != 1U ||
	    owner->depth != expected->layout.qlen || owner->depth < 2U ||
	    owner->depth > A7_ACPM_SRAM_BYTES / sizeof(*ring) ||
	    owner->initial_rx_rear >= owner->depth ||
	    memcmp(&expected->framework, &owner->prepared_framework, sizeof(expected->framework)) ||
	    memcmp(&expected->pmic_channel, &owner->prepared_channel, sizeof(expected->pmic_channel)))
		goto fault;
	/* Ordinary RAM scratch, sized only from a bounded queue depth. */
	ring = kvcalloc(owner->depth, sizeof(*ring), GFP_KERNEL);
	if (!ring) {
		ret = -ENOMEM;
		goto fault;
	}
	budget = (u64)owner->life.timeout_ms * A7_RX_NS_PER_MS;
	last = start_ns;
	rear = owner->initial_rx_rear;
	for (;;) {
		now = ktime_get_ns();
		if (now < last)
			goto fault;
		last = now;
		/* Keep the existing conservative millisecond lifecycle deadline.
		 * Include all preparation, publication and polling time.
		 */
		if (now - start_ns >= budget ||
		    rx_ms(now) - owner->life.start_ms >= owner->life.timeout_ms)
			goto expired;
		if (!(readl(notify->regs + A7_RX_INTMR1) & A7_RX_BIT))
			goto fault;
		if (readl(notify->regs + A7_RX_INTSR1) & A7_RX_BIT) {
			/* No RX rear advancement; only a bounded stable sample. */
			if (a7_acpm_read_single_rx(rx_read_word, (void *)tx,
					A7_ACPM_SRAM_BYTES, expected, 0U, &obs))
				goto fault;
			if (!obs.has_frame || s->ap_tx_front != owner->plan.next_front ||
			    s->ap_tx_rear != s->ap_tx_front ||
			    s->ap_rx_rear != rear ||
			    !(readl(notify->regs + A7_RX_INTMR1) & A7_RX_BIT) ||
			    !(readl(notify->regs + A7_RX_INTSR1) & A7_RX_BIT))
				goto fault;
			now = ktime_get_ns();
			if (now < last)
				goto fault;
			if (now - start_ns >= budget ||
			    rx_ms(now) - owner->life.start_ms >= owner->life.timeout_ms)
				goto expired;
			for (i = 0; i < A7_ACPM_NUM_COMMAND_WORDS; i++)
				ring[rear].word[i] = obs.frame[i];
			if (a7_acpm_owner_observe(owner, owner->generation, ring,
					owner->depth, rear, s->ap_rx_front, rx_ms(now)) ||
			    owner->phase != A7_ACPM_OWNER_REPLY)
				goto fault;
			/* Only the retained reply is ready for a future ACK stage. */
			kvfree(ring);
			return 0;
		}
		/* Lab polling policy, not a measured firmware timing requirement. */
		usleep_range(50, 100);
	}
expired:
	/* Expire against an empty synthetic observation; do not consume late RX.
	 * The exact deadline timestamp is valid for the modular lifecycle.
	 */
	(void)a7_acpm_owner_observe(owner, owner->generation, ring,
		owner->depth, rear, rear, owner->life.start_ms + owner->life.timeout_ms);
	ret = -ETIMEDOUT;
fault:
	notify->state = A7_NOTIFY_FAULT;
	owner->phase = A7_ACPM_OWNER_FAULT;
	kvfree(ring);
	return ret;
}
