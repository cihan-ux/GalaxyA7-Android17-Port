/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef A7_ACPM_MMIO_ACK_LAB_H
#define A7_ACPM_MMIO_ACK_LAB_H
#include "exynos7885-acpm-mmio-rx-lab.h"

/*
 * Compile-only single-reply dequeue and IRQ acknowledgement proposal.
 * Same exclusive session lock, mappings and monotonic origin as RX.
 * No active driver caller. No recovery or automatic retries.
 * A failed operation may have already advanced rear or cleared IRQ.
 */
int a7_acpm_mmio_ack_reply(struct a7_acpm_mmio_notify *notify,
	const struct a7_acpm_mmio_tx *tx, struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected, u64 start_ns,
	struct a7_acpm_reply_decision *out);
#endif
