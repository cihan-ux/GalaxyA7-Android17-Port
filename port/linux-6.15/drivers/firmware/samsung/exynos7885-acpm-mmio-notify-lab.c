// SPDX-License-Identifier: GPL-2.0-only
/* Compile-only controller-owner notification proposal. No driver binding. */
#include <linux/errno.h>
#include <linux/io.h>
#include "exynos7885-acpm-mmio-notify-lab.h"

#define A7_NOTIFY_INTGR0 0x08U
#define A7_NOTIFY_INTMR1 0x24U
#define A7_NOTIFY_INTSR1 0x28U
#define A7_NOTIFY_BIT (1U << A7_ACPM_PMIC_CHANNEL)

int a7_acpm_mmio_notify_once(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner)
{
	const struct a7_legacy_channel_info *ch;

	if (!notify || !tx || !owner || !notify->regs || !tx->base)
		return -EINVAL;
	if (notify->state != A7_NOTIFY_NEW)
		return -EBUSY;
	if (tx->state != A7_MMIO_TX_STAGED ||
	    owner->phase != A7_ACPM_OWNER_PREPARED ||
	    owner->life.state != A7_ACPM_WAIT_PENDING ||
	    !owner->generation || tx->generation != owner->generation ||
	    owner->plan.channel_id != A7_ACPM_PMIC_CHANNEL ||
	    owner->prepared_channel.id != A7_ACPM_PMIC_CHANNEL ||
	    owner->prepared_channel.ap_poll != 1U ||
	    owner->plan.doorbell_offset != A7_NOTIFY_INTGR0 ||
	    owner->plan.doorbell_value != (A7_NOTIFY_BIT << 16))
		goto fault;

	ch = &owner->prepared_channel.ch;
	/* All SRAM offsets originate in the previously validated TX stage;
	 * reject out-of-window or unaligned values independently here.
	 */
	if ((ch->rx_front | ch->rx_rear | ch->tx_front | ch->tx_rear) & 3U ||
	    ch->rx_front > A7_ACPM_SRAM_BYTES - 4U ||
	    ch->rx_rear > A7_ACPM_SRAM_BYTES - 4U ||
	    ch->tx_front > A7_ACPM_SRAM_BYTES - 4U ||
	    ch->tx_rear > A7_ACPM_SRAM_BYTES - 4U)
		goto fault;
	if (readl(tx->base + ch->rx_front) != owner->plan.next_front ||
	    readl(tx->base + ch->rx_rear) != owner->initial_tx_front ||
	    readl(tx->base + ch->tx_front) != owner->initial_rx_rear ||
	    readl(tx->base + ch->tx_rear) != owner->initial_rx_rear)
		goto fault;
	/* Never modify masks or clear another pending request. */
	if (!(readl(notify->regs + A7_NOTIFY_INTMR1) & A7_NOTIFY_BIT) ||
	    (readl(notify->regs + A7_NOTIFY_INTSR1) & A7_NOTIFY_BIT))
		goto fault;

	notify->state = A7_NOTIFY_FAULT;
	notify->generation = owner->generation;
	/* Proposed cross-window ordering; not verified on Exynos7885 silicon. */
	wmb();
	writel(A7_NOTIFY_BIT << 16, notify->regs + A7_NOTIFY_INTGR0);
	/* A status read is not a firmware receipt or completion. */
	(void)readl(notify->regs + A7_NOTIFY_INTSR1);
	if (a7_acpm_owner_dispatched(owner, notify->generation, 1U))
		goto fault;
	notify->state = A7_NOTIFY_SENT;
	return 0;
fault:
	notify->state = A7_NOTIFY_FAULT;
	owner->phase = A7_ACPM_OWNER_FAULT;
	return -EIO;
}
