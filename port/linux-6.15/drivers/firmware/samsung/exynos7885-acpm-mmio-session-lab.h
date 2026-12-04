/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef A7_ACPM_MMIO_SESSION_LAB_H
#define A7_ACPM_MMIO_SESSION_LAB_H
#include <linux/mutex.h>
#include "exynos7885-acpm-mmio-ack-lab.h"

/*
 * Unbound research session, not a platform driver. The controller owner
 * must supply exclusive mappings, keep them alive through close, and
 * prevent concurrent mailbox-core ownership. No physical use authorized.
 * Zero-initialize once before init, never reinitialize after a fault.
 * Do not copy the session or race init with read/close.
 */
struct a7_acpm_mmio_session {
	struct mutex lock;
	void __iomem *sram, *regs;
	struct a7_acpm_descriptor_snapshot expected;
	struct a7_acpm_read_owner owner;
	unsigned int initialized, fault, closed;
};

int a7_acpm_mmio_session_init(struct a7_acpm_mmio_session *session,
	void __iomem *sram, void __iomem *regs,
	const struct a7_acpm_descriptor_snapshot *expected);
int a7_acpm_mmio_session_read(struct a7_acpm_mmio_session *session,
	unsigned int type, unsigned int reg, unsigned int timeout_ms,
	unsigned char *out);
/* Internal batch interface: caller MUST hold session->lock throughout. */
int a7_acpm_mmio_session_read_locked(struct a7_acpm_mmio_session *session,
	unsigned int type, unsigned int reg, unsigned int timeout_ms,
	unsigned char *out);
void a7_acpm_mmio_session_close(struct a7_acpm_mmio_session *session);
#endif
