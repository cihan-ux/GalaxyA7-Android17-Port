/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef S2MPU08_A7_MMIO_QUERY_LAB_H
#define S2MPU08_A7_MMIO_QUERY_LAB_H
#include <linux/errno.h>
#include "s2mpu08-a7-read-state-lab.h"
#include "../firmware/samsung/exynos7885-acpm-mmio-session-lab.h"

struct s2mpu08_a7_mmio_query {
	struct a7_acpm_mmio_session *session;
	unsigned int timeout_ms;
};

static inline int s2mpu08_a7_mmio_byte(void *context, unsigned int type,
				     unsigned int reg)
{
	struct s2mpu08_a7_mmio_query *q = context;
	unsigned char value;
	int ret = a7_acpm_mmio_session_read_locked(q->session, type, reg,
						   q->timeout_ms, &value);
	return ret ? ret : (int)value;
}

/* No registration; the session mutex covers both decoded observations.
 * Timeout applies per transaction, not to the complete batch.
 * Caller must keep the session and its mappings alive.
 */
static inline int s2mpu08_a7_mmio_state(struct a7_acpm_mmio_session *s,
		unsigned int rail, unsigned int timeout_ms,
		struct s2mpu08_a7_state *out)
{
	struct s2mpu08_a7_mmio_query q = {s, timeout_ms};
	int ret = -EIO;

	if (!s || !s->initialized || !out || !timeout_ms ||
	    timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS ||
	    (rail != S2MPU08_A7_LDO2_CHANNEL && rail != S2MPU08_A7_LDO35_CHANNEL))
		return -EINVAL;
	mutex_lock(&s->lock);
	if (!s->closed && !s->fault) {
		ret = s2mpu08_a7_read_state(s2mpu08_a7_mmio_byte, &q, rail, out);
		if (ret) {
			s->fault = 1U;
			s->owner.phase = A7_ACPM_OWNER_FAULT;
			ret = -EIO;
		}
	}
	mutex_unlock(&s->lock);
	return ret;
}
#endif
