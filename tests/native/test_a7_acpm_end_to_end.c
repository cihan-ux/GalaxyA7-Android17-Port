/* SPDX-License-Identifier: GPL-2.0-only */
/* Exercise the actual helpers through one shared ordinary-RAM transport. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "exynos7885-acpm-descriptor-snapshot-lab.h"
#include "exynos7885-acpm-read-plan-lab.h"
#include "exynos7885-acpm-pmic-client-lab.h"
#include "s2mpu08-a7-read-state-lab.h"

#define DEPTH 4U
#define TX_REAR 0x100U
#define TX_FRONT 0x104U
#define RX_REAR 0x108U
#define RX_FRONT 0x10cU
#define TX_BASE 0x200U
#define RX_BASE 0x400U
#define PMIC_BIT 4U
#define OTHER_BIT 8U

struct transport {
	unsigned char ram[A7_ACPM_SRAM_BYTES];
	struct a7_acpm_descriptor_snapshot geometry;
	unsigned int status, tx_stage, ack_stage, notifications;
};

static void put(struct transport *m, unsigned int offset, unsigned int value)
{
	assert(offset % 4U == 0 && offset <= sizeof(m->ram) - 4U);
	for (unsigned int i = 0; i < 4; i++)
		m->ram[offset + i] = (unsigned char)(value >> (8U * i));
}
static unsigned int get(void *context, unsigned int view, unsigned int offset)
{
	struct transport *m = context;
	unsigned int value = 0;
	assert(view <= 1 && offset % 4U == 0 && offset <= sizeof(m->ram) - 4U);
	for (unsigned int i = 0; i < 4; i++)
		value |= (unsigned int)m->ram[offset + i] << (8U * i);
	return value;
}
static void fixture(struct transport *m)
{
	const unsigned int base = 0x900U + 2U * 72U;
	memset(m, 0, sizeof(*m));
	put(m, A7_ACPM_INITDATA_OFFSET + 8U, 0x900U);
	put(m, A7_ACPM_INITDATA_OFFSET + 24U, 4U);
	put(m, base, 2U); put(m, base + 12U, 1U);
	put(m, base + 16U, TX_REAR); put(m, base + 20U, TX_FRONT);
	put(m, base + 24U, TX_BASE); put(m, base + 40U, RX_REAR);
	put(m, base + 44U, RX_FRONT); put(m, base + 48U, RX_BASE);
	put(m, base + 52U, DEPTH); put(m, base + 56U, 16U);
	put(m, base + 68U, 1U);
	put(m, TX_REAR, 3); put(m, TX_FRONT, 3);
	put(m, RX_REAR, 3); put(m, RX_FRONT, 3);
	m->status = OTHER_BIT;
	assert(a7_acpm_read_pmic_descriptor(get, m, sizeof(m->ram), &m->geometry) == 0);
}

static int tx_sink(void *context, enum a7_acpm_tx_event event,
		   unsigned int offset, unsigned int value)
{
	struct transport *m = context;
	unsigned int stage = m->tx_stage++;
	unsigned int front = get(m, 0, TX_FRONT);

	switch (event) {
	case A7_ACPM_TX_WORD:
		assert(stage < 4 && offset == TX_BASE + front * 16U + stage * 4U);
		assert(front == get(m, 0, TX_REAR));
		put(m, offset, value);
		break;
	case A7_ACPM_TX_ORDER_PAYLOAD:
		assert(stage == 4);
		break;
	case A7_ACPM_TX_FRONT:
		assert(stage == 5 && offset == TX_FRONT && value == (front + 1U) % DEPTH);
		put(m, offset, value);
		break;
	case A7_ACPM_TX_ORDER_FRONT:
		assert(stage == 6);
		break;
	case A7_ACPM_TX_DOORBELL:
		assert(stage == 7 && offset == 8U && value == 0x40000U);
		m->notifications++;
		break;
	default:
		assert(0);
	}
	return 0;
}

/* A deliberately synthetic firmware: it reads the queued command, not owner.plan. */
static void firmware_reply(struct transport *m, unsigned int status, unsigned int value,
			   unsigned int wrong_identity)
{
	unsigned int tx = get(m, 0, TX_REAR), rx = get(m, 0, RX_FRONT);
	unsigned int word = get(m, 0, TX_BASE + 16U * tx);
	assert(m->tx_stage == 8 && (tx + 1U) % DEPTH == get(m, 0, TX_FRONT));
	assert(rx == get(m, 0, RX_REAR) && !(m->status & PMIC_BIT));
	assert(get(m, 0, TX_BASE + 16U * tx + 4U) == 0);
	assert(get(m, 0, TX_BASE + 16U * tx + 8U) == 0);
	assert(get(m, 0, TX_BASE + 16U * tx + 12U) == 0);
	put(m, TX_REAR, (tx + 1U) % DEPTH);
	put(m, RX_BASE + rx * 16U, word ^ wrong_identity);
	put(m, RX_BASE + rx * 16U + 4U, (status << 24) | (value << 8));
	put(m, RX_BASE + rx * 16U + 8U, 0);
	put(m, RX_BASE + rx * 16U + 12U, 0);
	put(m, RX_FRONT, (rx + 1U) % DEPTH);
	m->status |= PMIC_BIT;
}

static int ack_read(void *context, struct a7_acpm_ack_sample *out)
{
	struct transport *m = context;
	struct a7_acpm_rx_observation obs;
	if (a7_acpm_read_single_rx(get, m, sizeof(m->ram), &m->geometry, 0, &obs))
		return -1;
	out->tx_front = obs.snapshot.ap_tx_front;
	out->tx_rear = obs.snapshot.ap_tx_rear;
	out->rx_front = obs.snapshot.ap_rx_front;
	out->rx_rear = obs.snapshot.ap_rx_rear;
	out->status = m->status;
	for (unsigned int i = 0; i < 4; i++)
		out->frame.word[i] = obs.frame[i];
	return 0;
}
static int ack_sink(void *context, enum a7_acpm_ack_event event,
		    unsigned int offset, unsigned int value)
{
	struct transport *m = context;
	unsigned int stage = m->ack_stage++;
	switch (event) {
	case A7_ACPM_ACK_ORDER_READ:
		assert(stage == 0);
		break;
	case A7_ACPM_ACK_REAR:
		assert(stage == 1 && offset == RX_REAR && value == get(m, 0, RX_FRONT));
		put(m, offset, value);
		break;
	case A7_ACPM_ACK_ORDER_REAR:
		assert(stage == 2);
		break;
	case A7_ACPM_ACK_CLEAR:
		assert(stage == 3 && offset == 0x20 && value == PMIC_BIT);
		assert(get(m, 0, RX_REAR) == get(m, 0, RX_FRONT));
		m->status &= ~value;
		break;
	case A7_ACPM_ACK_ORDER_IRQ:
		assert(stage == 4);
		break;
	default:
		assert(0);
	}
	return 0;
}
static void begin(struct transport *m, struct a7_acpm_read_owner *owner, unsigned int now, unsigned int type, unsigned int reg)
{
	struct a7_acpm_rx_observation obs;
	const struct a7_acpm_descriptor_snapshot *s = &obs.snapshot;
	m->tx_stage = m->ack_stage = 0;
	assert(a7_acpm_read_single_rx(get, m, sizeof(m->ram), &m->geometry, 1, &obs) == 0);
	assert(!obs.has_frame && m->status == OTHER_BIT);
	assert(a7_acpm_owner_prepare(owner, &s->framework, &s->pmic_channel, type, reg,
		s->ap_tx_front, s->ap_tx_rear, s->ap_rx_front, s->ap_rx_rear, now, 20) == 0);
	assert(a7_acpm_owner_publish_mock(owner, owner->generation, &s->framework, &s->pmic_channel,
		s->ap_tx_front, s->ap_tx_rear, s->ap_rx_front, s->ap_rx_rear, tx_sink, m) == 0);
}
static int observe(struct transport *m, struct a7_acpm_read_owner *owner, unsigned int now)
{
	struct a7_acpm_rx_observation obs;
	struct s2mpu08_a7_acpm_frame ring[DEPTH] = {{{0}}};
	const struct a7_acpm_descriptor_snapshot *s = &obs.snapshot;
	assert(a7_acpm_read_single_rx(get, m, sizeof(m->ram), &m->geometry, 0, &obs) == 0);
	assert(s->layout.qlen == DEPTH);
	if (obs.has_frame)
		for (unsigned int i = 0; i < 4; i++)
			ring[s->ap_rx_rear].word[i] = obs.frame[i];
	return a7_acpm_owner_observe(owner, owner->generation, ring, DEPTH,
		s->ap_rx_rear, s->ap_rx_front, now);
}

struct regulator_fixture {
	struct transport *m;
	unsigned int now, error;
};

static int exchange(void *context, struct a7_acpm_read_owner *owner,
		    unsigned int type, unsigned int reg)
{
	struct regulator_fixture *f = context;
	struct a7_acpm_reply_decision result;
	unsigned int word, value;

	f->now += 30;
	begin(f->m, owner, f->now, type, reg);
	/* Simulated PMIC reads the actual queued type and register. */
	word = get(f->m, 0, TX_BASE + 16U * get(f->m, 0, TX_REAR));
	switch (word & 0xffffU) {
	case 0x0000: value = 0; break;
	case 0x012d: value = 0xc0 | 10U; break;
	case 0x014f: value = 48; break;
	case 0x01ff: value = 0; break;
	case 0x0150: value = 0xc0; break;
	case 0x0175: value = 0; break;
	default: assert(0); return -1;
	}
	firmware_reply(f->m, f->error, value, 0);
	if (observe(f->m, owner, f->now + 1))
		return -1;
	return a7_acpm_owner_ack_mock(owner, owner->generation, &f->m->geometry.framework,
		&f->m->geometry.pmic_channel, ack_read, ack_sink, f->m, &result);
}

static void test_regulator_bridge(struct transport *m)
{
	struct regulator_fixture f = {.m = m};
	struct a7_acpm_pmic_read_client client = {.exchange = exchange, .context = &f};
	struct s2mpu08_a7_state state;

	fixture(m);
	assert(!s2mpu08_a7_read_state(a7_acpm_pmic_read_byte, &client, 2, &state));
	assert(state.revision == 0 && state.selector == 10 && state.enabled == 1);
	assert(!s2mpu08_a7_read_state(a7_acpm_pmic_read_byte, &client, 35, &state));
	assert(state.revision == 0 && state.selector == 48 && state.enabled == 1);
	assert(m->notifications == 14 && client.owner.generation == 14);
	assert(a7_acpm_pmic_read_byte(&client, 2, 0) < 0 && !client.fault);
	assert(a7_acpm_pmic_read_byte(&client, 1, 0x51) < 0 && !client.fault);
	assert(m->notifications == 14);
	f.error = 2;
	assert(a7_acpm_pmic_read_byte(&client, 0, 0) < 0 && client.fault);
	assert(client.owner.phase == A7_ACPM_OWNER_FAULT);
	assert(a7_acpm_pmic_read_byte(&client, 0, 0) < 0 && m->notifications == 15);
	puts("PASS: regulator queries through 14 completed ACPM reads and sticky failure");
}

int main(void)
{
	static struct transport m;
	struct a7_acpm_read_owner owner = {0};
	struct a7_acpm_reply_decision result;
	unsigned int i;
	fixture(&m);
	/* Ring wrap and 6-bit sequence rollover, with one synthetic error reply. */
	for (i = 0; i < 70; i++) {
		unsigned int now = 100U + i * 30U, status = i == 32 ? 2U : 0U;
		begin(&m, &owner, now, 1, 0x4f);
		assert(owner.plan.sequence == i % 63U + 1U);
		assert(owner.generation == i + 1U);
		assert(observe(&m, &owner, now + 1U) == 0 && owner.phase == A7_ACPM_OWNER_WAITING);
		firmware_reply(&m, status, i, 0);
		assert(observe(&m, &owner, now + 2U) == 0 && owner.phase == A7_ACPM_OWNER_REPLY);
		assert(a7_acpm_owner_ack_mock(&owner, owner.generation, &m.geometry.framework,
			&m.geometry.pmic_channel, ack_read, ack_sink, &m, &result) == 0);
		assert(owner.phase == A7_ACPM_OWNER_IDLE && result.firmware_status == status);
		assert(result.response_value == (status ? 0U : i));
		assert(m.status == OTHER_BIT && m.ack_stage == 5);
		assert(get(&m, 0, TX_FRONT) == get(&m, 0, TX_REAR));
		assert(get(&m, 0, RX_FRONT) == get(&m, 0, RX_REAR));
	}
	assert(m.notifications == 70);
	/* A reply at the deadline is not consumed or acknowledged. */
	begin(&m, &owner, 2300, 1, 0x4f);
	firmware_reply(&m, 0, 0x55, 0);
	assert(observe(&m, &owner, 2320) == -1);
	assert(owner.phase == A7_ACPM_OWNER_FAULT && owner.life.state == A7_ACPM_WAIT_EXPIRED);
	assert(m.ack_stage == 0 && m.status == (OTHER_BIT | PMIC_BIT));
	/* Independent session, unexpected identity must also remain unconsumed. */
	fixture(&m); memset(&owner, 0, sizeof(owner));
	begin(&m, &owner, 100, 1, 0x4f);
	firmware_reply(&m, 0, 0x55, 1);
	assert(observe(&m, &owner, 102) == -1 && owner.phase == A7_ACPM_OWNER_FAULT);
	assert(m.ack_stage == 0 && m.status == (OTHER_BIT | PMIC_BIT));
	puts("PASS: 70 end-to-end RAM transactions, sequence rollover, firmware error, late and wrong reply");
	test_regulator_bridge(&m);
	return 0;
}
