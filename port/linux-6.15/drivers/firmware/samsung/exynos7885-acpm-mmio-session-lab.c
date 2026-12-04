// SPDX-License-Identifier: GPL-2.0-only
/* Explicit object only. No mapping, registration, or platform caller. */
#include <linux/errno.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include "exynos7885-acpm-mmio-session-lab.h"

#define A7_SESSION_INTMR1 0x24U
#define A7_SESSION_INTSR1 0x28U
#define A7_SESSION_BIT (1U << A7_ACPM_PMIC_CHANNEL)
#define A7_SESSION_NS_PER_MS 1000000ULL

static unsigned int session_word(void *context, unsigned int view,
				 unsigned int offset)
{
	struct a7_acpm_mmio_session *s = context;

	(void)view;
	return readl(s->sram + offset);
}

static int session_idle(struct a7_acpm_mmio_session *s,
			struct a7_acpm_descriptor_snapshot *out)
{
	struct a7_acpm_rx_observation obs;

	if (!(readl(s->regs + A7_SESSION_INTMR1) & A7_SESSION_BIT) ||
	    (readl(s->regs + A7_SESSION_INTSR1) & A7_SESSION_BIT) ||
	    a7_acpm_read_single_rx(session_word, s, A7_ACPM_SRAM_BYTES,
				  &s->expected, 1U, &obs) ||
	    obs.has_frame ||
	    obs.snapshot.ap_tx_front != obs.snapshot.ap_tx_rear ||
	    obs.snapshot.ap_rx_front != obs.snapshot.ap_rx_rear ||
	    obs.snapshot.ap_tx_front != s->expected.ap_tx_front ||
	    obs.snapshot.ap_rx_rear != s->expected.ap_rx_rear ||
	    !(readl(s->regs + A7_SESSION_INTMR1) & A7_SESSION_BIT) ||
	    (readl(s->regs + A7_SESSION_INTSR1) & A7_SESSION_BIT))
		return -EIO;
	*out = obs.snapshot;
	return 0;
}

int a7_acpm_mmio_session_init(struct a7_acpm_mmio_session *s,
	void __iomem *sram, void __iomem *regs,
	const struct a7_acpm_descriptor_snapshot *expected)
{
	struct a7_acpm_descriptor_snapshot fresh;

	if (!s || !sram || !regs || sram == regs || !expected ||
	    s->initialized || s->fault || s->closed || s->owner.generation ||
	    s->owner.phase != A7_ACPM_OWNER_IDLE)
		return -EINVAL;
	mutex_init(&s->lock);
	s->initialized = 1U;
	s->sram = sram;
	s->regs = regs;
	s->expected = *expected;
	if (expected->layout.polling != 1U ||
	    expected->pmic_channel.id != A7_ACPM_PMIC_CHANNEL ||
	    expected->ap_tx_front != expected->ap_tx_rear ||
	    expected->ap_rx_front != expected->ap_rx_rear ||
	    session_idle(s, &fresh)) {
		s->fault = 1U;
		s->owner.phase = A7_ACPM_OWNER_FAULT;
		return -EIO;
	}
	s->expected = fresh;
	return 0;
}

static int session_budget(u64 start, unsigned int timeout)
{
	u64 now = ktime_get_ns();

	if (now < start)
		return -EIO;
	if (now - start >= (u64)timeout * A7_SESSION_NS_PER_MS ||
	    (unsigned int)div_u64(now, A7_SESSION_NS_PER_MS) -
	    (unsigned int)div_u64(start, A7_SESSION_NS_PER_MS) >= timeout)
		return -ETIMEDOUT;
	return 0;
}

int a7_acpm_mmio_session_read_locked(struct a7_acpm_mmio_session *s,
	unsigned int type, unsigned int reg, unsigned int timeout_ms,
	unsigned char *out)
{
	struct a7_acpm_descriptor_snapshot fresh;
	struct a7_acpm_mmio_tx tx = { 0 };
	struct a7_acpm_mmio_notify notify = { 0 };
	struct a7_acpm_reply_decision result;
	u64 start;
	int ret = -EIO;

	if (!s || !s->initialized || !out || !timeout_ms ||
	    timeout_ms > A7_ACPM_WAIT_TIMEOUT_MAX_MS ||
	    !((type == A7_ACPM_TOP_TYPE && reg == 0U) ||
	      (type == A7_ACPM_PMIC_TYPE &&
	       (reg == 0x2dU || reg == 0x4fU || reg == 0x50U ||
		reg == 0x75U || reg == 0xffU))))
		return -EINVAL;
	lockdep_assert_held(&s->lock);
	if (s->closed || s->fault)
		return -EIO;
	start = ktime_get_ns();
	if (session_idle(s, &fresh) ||
	    a7_acpm_owner_prepare(&s->owner, &fresh.framework, &fresh.pmic_channel,
		type, reg, fresh.ap_tx_front, fresh.ap_tx_rear,
		fresh.ap_rx_front, fresh.ap_rx_rear,
		(unsigned int)div_u64(start, A7_SESSION_NS_PER_MS), timeout_ms))
		goto fault;
	tx.base = s->sram;
	notify.regs = s->regs;
	ret = session_budget(start, timeout_ms);
	if (ret)
		goto fault;
	ret = a7_acpm_mmio_stage_tx(&tx, &s->owner, &fresh);
	if (ret)
		goto fault;
	ret = session_budget(start, timeout_ms);
	if (ret)
		goto fault;
	ret = a7_acpm_mmio_notify_once(&notify, &tx, &s->owner);
	if (ret)
		goto fault;
	ret = a7_acpm_mmio_wait_reply(&notify, &tx, &s->owner, &fresh, start);
	if (ret)
		goto fault;
	ret = a7_acpm_mmio_ack_reply(&notify, &tx, &s->owner, &fresh, start, &result);
	if (ret)
		goto fault;
	if (notify.state != A7_NOTIFY_ACKED ||
	    s->owner.phase != A7_ACPM_OWNER_IDLE ||
	    result.firmware_status || result.response_value > 255U) {
		ret = -EIO;
		goto fault;
	}
	/* Advance the expected indices only after a completed ACK.
	 * The next request must observe these exact empty indices.
	 */
	s->expected.ap_tx_front = s->expected.ap_tx_rear = s->owner.plan.next_front;
	s->expected.ap_rx_front = s->expected.ap_rx_rear = result.next_rear;
	ret = session_budget(start, timeout_ms);
	if (ret)
		goto fault;
	*out = (unsigned char)result.response_value;
	return 0;
fault:
	s->fault = 1U;
	s->owner.phase = A7_ACPM_OWNER_FAULT;
	return ret;
}

int a7_acpm_mmio_session_read(struct a7_acpm_mmio_session *s,
	unsigned int type, unsigned int reg, unsigned int timeout_ms,
	unsigned char *out)
{
	int ret;

	if (!s || !s->initialized)
		return -EINVAL;
	mutex_lock(&s->lock);
	ret = a7_acpm_mmio_session_read_locked(s, type, reg, timeout_ms, out);
	mutex_unlock(&s->lock);
	return ret;
}

/* Close waits for the in-flight call; it cannot drain or recover firmware.
 * The owner still must ensure no new API callers before freeing storage.
 */
void a7_acpm_mmio_session_close(struct a7_acpm_mmio_session *s)
{
	if (!s || !s->initialized)
		return;
	mutex_lock(&s->lock);
	s->closed = 1U;
	s->sram = NULL;
	s->regs = NULL;
	mutex_unlock(&s->lock);
}
