/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "s2mpu08-a7-read-state-lab.h"

struct mock {
	unsigned int rev, l2, l35, l36, ext, seq;
	unsigned int calls, fail_at, change_at, wide_at;
};

static int fake_read(void *context, unsigned int slave, unsigned int reg)
{
	struct mock *m = context;

	m->calls++;
	if (m->calls == m->fail_at)
		return -5;
	if (m->calls == m->wide_at)
		return 256;
	if (m->calls == m->change_at)
		m->l35 ^= 1U;
	if (slave == A7_S2MPU08_TOP && reg == A7_S2MPU08_ID)
		return m->rev;
	assert(slave == A7_S2MPU08_PMIC);
	switch (reg) {
	case S2MPU08_A7_LDO2_VSEL_REG: return m->l2;
	case S2MPU08_A7_LDO35_VSEL_REG: return m->l35;
	case A7_S2MPU08_L36: return m->l36;
	case A7_S2MPU08_SEQ44: return m->seq;
	case A7_S2MPU08_EXT: return m->ext;
	default: assert(0); return -1;
	}
}

int main(void)
{
	struct mock m = {.rev = 1, .l2 = 0xff, .l35 = 0xc0 | 48U};
	struct s2mpu08_a7_state out;
	unsigned int ext, mode, seq, i;

	assert(!s2mpu08_a7_read_state(fake_read, &m, 2, &out));
	assert(out.revision == 1 && out.selector == 63 && out.enabled == 1);
	assert(!s2mpu08_a7_read_state(fake_read, &m, 35, &out));
	assert(out.selector == 48 && out.enabled == 1);
	m.l35 = 48;
	assert(!s2mpu08_a7_read_state(fake_read, &m, 35, &out));
	assert(out.enabled == 0);
	m.rev = 0;
	/* Exhaust every relevant EXT, LDO36 enable and sequence nibble. */
	for (ext = 0; ext < 2; ext++)
		for (mode = 0; mode < 4; mode++)
			for (seq = 0; seq < 16; seq++) {
				m.ext = ext << 3;
				m.l36 = mode << 6;
				m.seq = seq << 4;
				assert(!s2mpu08_a7_read_state(fake_read, &m, 35, &out));
				assert(out.enabled == (ext || (mode && !seq)));
			}
	m.ext = 0;
	m.l36 = 0xc0;
	m.seq = 0;
	for (i = 1; i <= 10; i++) {
		m.calls = 0;
		m.fail_at = i;
		out = (struct s2mpu08_a7_state){99, 99, 99};
		assert(s2mpu08_a7_read_state(fake_read, &m, 35, &out) < 0);
		assert(out.revision == 99 && out.selector == 99 && out.enabled == 99);
	}
	m.fail_at = 0;
	m.calls = 0;
	m.change_at = 7;
	m.l35 = 30;
	assert(s2mpu08_a7_read_state(fake_read, &m, 35, &out) < 0);
	m.change_at = 0;
	m.calls = 0;
	m.wide_at = 1;
	assert(s2mpu08_a7_read_state(fake_read, &m, 35, &out) < 0);
	m.wide_at = 0;
	m.l35 = 49;
	assert(s2mpu08_a7_read_state(fake_read, &m, 35, &out) < 0);
	assert(s2mpu08_a7_read_state(fake_read, &m, 36, &out) < 0);
	assert(s2mpu08_a7_read_state(0, &m, 35, &out) < 0);
	puts("PASS: 128 rev0 LDO35 states, read faults, changed samples and voltage bounds");
	return 0;
}
