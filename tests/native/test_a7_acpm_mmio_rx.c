/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual RX code with host-only fake MMIO and monotonic clock. */
#include <stdint.h>
#include <stdlib.h>
#define main previous_end_to_end_main
#include "test_a7_acpm_end_to_end.c"
#undef main

#define __iomem
typedef uint64_t u64;
#define GFP_KERNEL 0
static struct transport fake;
static unsigned char mailbox_regs[0x1000];
static u64 clock_ns;
static unsigned int mask, inject, sleeps, fail_alloc;
static unsigned int ack_writes, clear_writes, reassert_writes, arrival, stuck_clear;
static unsigned int actual_tx, actual_doorbells, fw_error;
static unsigned int rail_mode, fail_read, changed_read;
struct mutex { unsigned int held; };
static void mutex_init(struct mutex *m) { m->held = 0; }
static void mutex_lock(struct mutex *m) { assert(!m->held); m->held = 1; }
static void mutex_unlock(struct mutex *m) { assert(m->held); m->held = 0; }
#define lockdep_assert_held(m) assert((m)->held)

static unsigned int readl(const void *ptr)
{
	uintptr_t p = (uintptr_t)ptr;
	uintptr_t base = (uintptr_t)mailbox_regs;

	if (p >= base && p < base + sizeof(mailbox_regs)) {
		if (p - base == 0x24)
			return mask;
		assert(p - base == 0x28);
		return fake.status;
	}
	base = (uintptr_t)fake.ram;
	assert(p >= base && p < base + sizeof(fake.ram));
	return get(&fake, 0, (unsigned int)(p - base));
}
static u64 ktime_get_ns(void) { return clock_ns; }
static u64 div_u64(u64 n, unsigned int d) { return n / d; }
static void *kvcalloc(size_t n, size_t size, int flags)
{
	(void)flags;
	return fail_alloc ? NULL : calloc(n, size);
}
static void kvfree(void *p) { free(p); }
static void usleep_range(unsigned int min, unsigned int max)
{
	(void)min;
	(void)max;
	sleeps++;
	clock_ns += 1000000ULL;
	if (inject && sleeps == 1U) {
		unsigned int value = 0x55;
		if (rail_mode) {
			unsigned int word = get(&fake, 0, TX_BASE + 16U * get(&fake, 0, TX_REAR));
			switch (word & 0xffffU) {
			case 0x0000: value = 0; break;
			case 0x012d: value = 0xca; break;
			case 0x014f: value = actual_doorbells == changed_read ? 47U : 48U; break;
			case 0x0150: value = 0xc0; break;
			case 0x0175: case 0x01ff: value = 0; break;
			default: assert(0);
			}
		}
		firmware_reply(&fake, actual_doorbells == fail_read && fail_read ? 2U : fw_error,
			value, inject == 2U ? 1U : 0U);
	}
}

#include "../../port/linux-6.15/drivers/firmware/samsung/exynos7885-acpm-mmio-rx-lab.c"

static void mb(void) { }
static void wmb(void) { }
static void writel(unsigned int value, void *ptr)
{
	uintptr_t p = (uintptr_t)ptr;
	uintptr_t base = (uintptr_t)mailbox_regs;
	if (p == base + 0x08U) {
		assert(value == 0x40000U && fake.tx_stage == 5U);
		actual_doorbells++;
		sleeps = 0;
		fake.tx_stage = 8U;
		fake.notifications++;
		return;
	}
	if (p >= (uintptr_t)fake.ram + TX_BASE &&
	    p < (uintptr_t)fake.ram + TX_BASE + DEPTH * 16U) {
		unsigned int offset = (unsigned int)(p - (uintptr_t)fake.ram);
		if (fake.tx_stage == 8U) fake.tx_stage = 0;
		assert(fake.tx_stage < 4U);
		assert(offset == TX_BASE + get(&fake, 0, TX_FRONT) * 16U + fake.tx_stage * 4U);
		put(&fake, offset, value);
		fake.tx_stage++;
		actual_tx++;
		return;
	}
	if (p == (uintptr_t)fake.ram + TX_FRONT) {
		assert(fake.tx_stage == 4U);
		assert(value == (get(&fake, 0, TX_FRONT) + 1U) % DEPTH);
		put(&fake, TX_FRONT, value);
		fake.tx_stage++;
		actual_tx++;
		return;
	}
	ack_writes++;
	if (p >= base && p < base + sizeof(mailbox_regs)) {
		assert(value == PMIC_BIT);
		if (p - base == 0x20) {
			clear_writes++;
			if (!stuck_clear)
				fake.status &= ~value;
			if (arrival) {
				unsigned int front = get(&fake, 0, RX_FRONT);
				put(&fake, RX_BASE + front * 16U, 0x1234);
				put(&fake, RX_FRONT, (front + 1U) % DEPTH);
			}
		} else {
			assert(p - base == 0x1c);
			reassert_writes++;
			fake.status |= value;
		}
		return;
	}
	assert(p == (uintptr_t)fake.ram + RX_REAR);
	put(&fake, RX_REAR, value);
}
#include "../../port/linux-6.15/drivers/firmware/samsung/exynos7885-acpm-mmio-ack-lab.c"
#include "../../port/linux-6.15/drivers/firmware/samsung/exynos7885-acpm-mmio-tx-lab.c"
#include "../../port/linux-6.15/drivers/firmware/samsung/exynos7885-acpm-mmio-notify-lab.c"
#include "../../port/linux-6.15/drivers/firmware/samsung/exynos7885-acpm-mmio-session-lab.c"
#include "s2mpu08-a7-mmio-query-lab.h"

static void setup(struct a7_acpm_read_owner *owner,
		  struct a7_acpm_mmio_tx *tx, struct a7_acpm_mmio_notify *notify)
{
	fixture(&fake);
	memset(owner, 0, sizeof(*owner));
	begin(&fake, owner, 100, 1, 0x4f);
	*tx = (struct a7_acpm_mmio_tx){.base = fake.ram, .state = A7_MMIO_TX_STAGED,
				       .generation = owner->generation};
	*notify = (struct a7_acpm_mmio_notify){.regs = mailbox_regs, .state = A7_NOTIFY_SENT,
					      .generation = owner->generation};
	clock_ns = 100000000ULL;
	mask = PMIC_BIT;
	inject = sleeps = fail_alloc = 0;
	ack_writes = clear_writes = reassert_writes = arrival = stuck_clear = 0;
	actual_tx = actual_doorbells = fw_error = 0;
	rail_mode = fail_read = changed_read = 0;
}

static void test_ack(void)
{
	struct a7_acpm_read_owner owner;
	struct a7_acpm_mmio_tx tx;
	struct a7_acpm_mmio_notify notify;
	struct a7_acpm_reply_decision result;
	const u64 start = 100000000ULL;
	unsigned int scenario;

	for (scenario = 0; scenario < 7; scenario++) {
		setup(&owner, &tx, &notify);
		firmware_reply(&fake, scenario == 6 ? 2U : 0U, 0x55, 0);
		assert(!a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start));
		memset(&result, 0x5a, sizeof(result));
		switch (scenario) {
		case 1: put(&fake, RX_BASE + 3U * 16U, 0x1234); break;
		case 2: clock_ns = 120000000ULL; break;
		case 3: arrival = 1; break;
		case 4: stuck_clear = 1; break;
		case 5: notify.generation++; break;
		default: break;
		}
		if (scenario == 0 || scenario == 6) {
			assert(!a7_acpm_mmio_ack_reply(&notify, &tx, &owner, &fake.geometry, start, &result));
			assert(owner.phase == A7_ACPM_OWNER_IDLE && notify.state == A7_NOTIFY_ACKED);
			assert(result.firmware_status == (scenario == 6 ? 2U : 0U));
			assert(result.response_value == (scenario == 6 ? 0U : 0x55U));
			assert(ack_writes == 2 && clear_writes == 1 && fake.status == OTHER_BIT);
			assert(get(&fake, 0, RX_REAR) == 0);
		} else {
			assert(a7_acpm_mmio_ack_reply(&notify, &tx, &owner, &fake.geometry, start, &result) < 0);
			assert(owner.phase == A7_ACPM_OWNER_FAULT && notify.state == A7_NOTIFY_FAULT);
			assert(result.response_value == 0x5a5a5a5aU);
			if (scenario == 3) {
				assert(ack_writes == 3 && reassert_writes == 1);
				assert(fake.status == (OTHER_BIT | PMIC_BIT));
			} else if (scenario == 4) {
				assert(ack_writes == 2 && clear_writes == 1);
			} else {
				assert(!ack_writes);
			}
		}
	}
	puts("PASS: seven physical ACK paths on fake MMIO, including arrival race");
}

static void session_fixture(struct a7_acpm_mmio_session *session)
{
	fixture(&fake);
	memset(session, 0, sizeof(*session));
	clock_ns = 100000000ULL;
	mask = PMIC_BIT;
	inject = 1;
	sleeps = fail_alloc = fw_error = 0;
	ack_writes = clear_writes = reassert_writes = arrival = stuck_clear = 0;
	actual_tx = actual_doorbells = 0;
	rail_mode = fail_read = changed_read = 0;
	assert(!a7_acpm_mmio_session_init(session, fake.ram, mailbox_regs, &fake.geometry));
}

static void test_session(void)
{
	struct a7_acpm_mmio_session session;
	unsigned char out;
	unsigned int i, scenario, writes;

	session_fixture(&session);
	for (i = 0; i < 70; i++) {
		sleeps = 0;
		out = 0xaa;
		assert(!a7_acpm_mmio_session_read(&session, 1, 0x4f, 20, &out));
		assert(out == 0x55 && session.owner.generation == i + 1);
		assert(session.owner.plan.sequence == i % 63U + 1U);
		assert(!session.fault && session.owner.phase == A7_ACPM_OWNER_IDLE);
		assert(fake.status == OTHER_BIT && !session.lock.held);
	}
	assert(actual_tx == 350 && actual_doorbells == 70 && ack_writes == 140);
	assert(a7_acpm_mmio_session_read(&session, 1, 0x51, 20, &out) == -EINVAL);
	assert(actual_doorbells == 70 && !session.fault);
	a7_acpm_mmio_session_close(&session);
	assert(a7_acpm_mmio_session_read(&session, 0, 0, 20, &out) < 0);
	assert(a7_acpm_mmio_session_init(&session, fake.ram, mailbox_regs, &fake.geometry) < 0);
	assert(actual_doorbells == 70);

	for (scenario = 0; scenario < 6; scenario++) {
		session_fixture(&session);
		out = 0xaa;
		switch (scenario) {
		case 0: inject = 0; break;
		case 1: inject = 2; break;
		case 2: fw_error = 2; break;
		case 3: arrival = 1; break;
		case 4: mask = 0; break;
		case 5: fail_alloc = 1; break;
		}
		assert(a7_acpm_mmio_session_read(&session, 0, 0, 20, &out) < 0);
		assert(out == 0xaa && session.fault && !session.lock.held);
		writes = actual_tx + actual_doorbells + ack_writes;
		assert(a7_acpm_mmio_session_read(&session, 0, 0, 20, &out) < 0);
		assert(writes == actual_tx + actual_doorbells + ack_writes);
		if (scenario == 4) assert(!writes);
		a7_acpm_mmio_session_close(&session);
	}
	puts("PASS: 70 full MMIO session transactions, six sticky failures and close");
}

static void test_rail_query(void)
{
	struct a7_acpm_mmio_session s;
	struct s2mpu08_a7_state state;
	unsigned int n;

	session_fixture(&s);
	rail_mode = 1;
	assert(!s2mpu08_a7_mmio_state(&s, 2, 20, &state));
	assert(state.revision == 0 && state.selector == 10 && state.enabled);
	assert(!s2mpu08_a7_mmio_state(&s, 35, 20, &state));
	assert(state.revision == 0 && state.selector == 48 && state.enabled);
	assert(actual_doorbells == 14 && !s.lock.held && !s.fault);
	assert(s2mpu08_a7_mmio_state(&s, 36, 20, &state) == -EINVAL);
	assert(actual_doorbells == 14);
	a7_acpm_mmio_session_close(&s);
	assert(s2mpu08_a7_mmio_state(&s, 35, 20, &state) < 0);

	session_fixture(&s);
	rail_mode = 1;
	fail_read = 3;
	state = (struct s2mpu08_a7_state){99, 99, 99};
	assert(s2mpu08_a7_mmio_state(&s, 35, 20, &state) < 0);
	assert(s.fault && state.selector == 99 && actual_doorbells == 3);
	n = actual_doorbells;
	assert(s2mpu08_a7_mmio_state(&s, 2, 20, &state) < 0);
	assert(actual_doorbells == n);
	a7_acpm_mmio_session_close(&s);

	session_fixture(&s);
	rail_mode = 1;
	changed_read = 7;
	assert(s2mpu08_a7_mmio_state(&s, 35, 20, &state) < 0);
	assert(s.fault && state.selector == 99 && actual_doorbells == 10);
	a7_acpm_mmio_session_close(&s);
	puts("PASS: MMIO-backed rail query, fourteen reads and fail-closed samples");
}

int main(void)
{
	struct a7_acpm_read_owner owner;
	struct a7_acpm_mmio_tx tx;
	struct a7_acpm_mmio_notify notify;
	const u64 start = 100000000ULL;

	setup(&owner, &tx, &notify);
	inject = 1;
	assert(!a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start));
	assert(owner.phase == A7_ACPM_OWNER_REPLY && owner.reply.response_value == 0x55);
	assert(fake.status == (OTHER_BIT | PMIC_BIT) && fake.ack_stage == 0);
	assert(get(&fake, 0, RX_REAR) == 3);
	setup(&owner, &tx, &notify);
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -ETIMEDOUT);
	assert(sleeps == 20 && owner.life.state == A7_ACPM_WAIT_EXPIRED);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && notify.state == A7_NOTIFY_FAULT);
	setup(&owner, &tx, &notify);
	firmware_reply(&fake, 0, 0x55, 0);
	clock_ns = 120000000ULL;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -ETIMEDOUT);
	assert(fake.status & PMIC_BIT);
	assert(get(&fake, 0, RX_REAR) == 3);
	setup(&owner, &tx, &notify);
	inject = 2;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -EIO);
	setup(&owner, &tx, &notify);
	mask = 0;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -EIO);
	assert(!sleeps);
	setup(&owner, &tx, &notify);
	notify.generation++;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -EIO);
	setup(&owner, &tx, &notify);
	fail_alloc = 1;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -ENOMEM);
	setup(&owner, &tx, &notify);
	clock_ns = start - 1;
	assert(a7_acpm_mmio_wait_reply(&notify, &tx, &owner, &fake.geometry, start) == -EIO);
	puts("PASS: eight actual RX polling paths with fake MMIO; no dequeue");
	test_ack();
	test_session();
	test_rail_query();
	return 0;
}
