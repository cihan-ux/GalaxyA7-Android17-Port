/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef EXYNOS7885_ACPM_MMIO_TX_LAB_H
#define EXYNOS7885_ACPM_MMIO_TX_LAB_H
#include <linux/io.h>
#include "exynos7885-acpm-descriptor-snapshot-lab.h"
#include "exynos7885-acpm-read-plan-lab.h"

#define A7_MMIO_TX_NEW 0U
#define A7_MMIO_TX_STAGED 1U
#define A7_MMIO_TX_FAULT 2U

/*
 * Compile-only first physical TX stage. Never instantiate on a handset
 * until firmware ownership, clocks, IRQ and recovery are verified.
 * Caller owns the sleepable session lock and the complete SRAM mapping.
 * Single-use per session: no reset, doorbell or completion implemented.
 */
struct a7_acpm_mmio_tx {
	void __iomem *base;
	unsigned int state;
	unsigned int generation;
};

int a7_acpm_mmio_stage_tx(struct a7_acpm_mmio_tx *tx,
	struct a7_acpm_read_owner *owner,
	const struct a7_acpm_descriptor_snapshot *expected);
#endif
