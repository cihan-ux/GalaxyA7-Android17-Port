/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef A7_ACPM_MMIO_RX_LAB_H
#define A7_ACPM_MMIO_RX_LAB_H
#include <linux/types.h>
#include "exynos7885-acpm-mmio-notify-lab.h"

/*
 * Compile-only polling proposal. Caller owns both mappings and the same
 * sleepable session lock from before prepare through eventual acknowledgement.
 * start_ns must be captured before prepare with ktime_get_ns(), and its
 * truncated millisecond representation supplied to owner_prepare().
 * No hardware execution, dequeue, interrupt clear or result publication.
 */
int a7_acpm_mmio_wait_reply(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected, u64 start_ns);
#endif
