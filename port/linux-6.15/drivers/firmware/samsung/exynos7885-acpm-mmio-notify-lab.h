/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef A7_ACPM_MMIO_NOTIFY_LAB_H
#define A7_ACPM_MMIO_NOTIFY_LAB_H
#include "exynos7885-acpm-mmio-tx-lab.h"

#define A7_NOTIFY_NEW 0U
#define A7_NOTIFY_SENT 1U
#define A7_NOTIFY_FAULT 2U
#define A7_NOTIFY_ACKED 3U

/*
 * Isolated physical notification proposal. No mapping or mailbox claim here.
 * Controller owner must provide its existing MMIO mapping and exclusively
 * serialize it with the SRAM session. Never mix with mailbox-core queued
 * requests. No caller, no live use, no reset or acknowledgement.
 */
struct a7_acpm_mmio_notify {
	void __iomem *regs;
	unsigned int state;
	unsigned int generation;
};

int a7_acpm_mmio_notify_once(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner);

#endif
