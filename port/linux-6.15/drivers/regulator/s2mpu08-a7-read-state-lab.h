/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef S2MPU08_A7_READ_STATE_LAB_H
#define S2MPU08_A7_READ_STATE_LAB_H

#include "s2mpu08-a7-voltage-lab.h"

/* Legacy TOP slave 0, PMIC slave 1; not ACPM channel numbers. */
#define A7_S2MPU08_TOP 0U
#define A7_S2MPU08_PMIC 1U
#define A7_S2MPU08_ID 0x00U
#define A7_S2MPU08_L36 0x50U
#define A7_S2MPU08_SEQ44 0x75U
#define A7_S2MPU08_EXT 0xffU

/*
 * Read-only transport boundary. Returns a byte 0..255 or a negative
 * error. No transport is provided here. Caller serializes the session.
 */
typedef int (*s2mpu08_a7_read_byte)(void *context, unsigned int slave,
				    unsigned int reg);
struct s2mpu08_a7_state {
	unsigned int revision;
	unsigned int selector;
	unsigned int enabled;
};

static inline int s2mpu08_a7_sample_state(s2mpu08_a7_read_byte read,
		void *context, unsigned int rail, struct s2mpu08_a7_state *out)
{
	struct s2mpu08_a7_state state;
	int id, control, ext, l36, seq;
	unsigned int reg;

	if (!read || !out)
		return -1;
	if (rail == S2MPU08_A7_LDO2_CHANNEL)
		reg = S2MPU08_A7_LDO2_VSEL_REG;
	else if (rail == S2MPU08_A7_LDO35_CHANNEL)
		reg = S2MPU08_A7_LDO35_VSEL_REG;
	else
		return -1;
	id = read(context, A7_S2MPU08_TOP, A7_S2MPU08_ID);
	if (id < 0 || id > 255)
		return -1;
	control = read(context, A7_S2MPU08_PMIC, reg);
	if (control < 0 || control > 255)
		return -1;
	state.revision = (unsigned int)id;
	state.selector = (unsigned int)control & S2MPU08_A7_VSEL_MASK;
	if (s2mpu08_a7_sel_to_voltage(rail, state.selector) < 0)
		return -1;
	state.enabled = !!((unsigned int)control & S2MPU08_A7_ENABLE_MASK);
	/*
	 * Mirror the legacy s2m_is_enabled_regmap rev0 LDO35 query.
	 * Unlike the historical implementation, reject every failed read.
	 * No workaround register is changed.
	 */
	if (id == 0 && rail == S2MPU08_A7_LDO35_CHANNEL) {
		ext = read(context, A7_S2MPU08_PMIC, A7_S2MPU08_EXT);
		if (ext < 0 || ext > 255)
			return -1;
		if (ext & 0x08) {
			state.enabled = 1;
		} else {
			l36 = read(context, A7_S2MPU08_PMIC, A7_S2MPU08_L36);
			if (l36 < 0 || l36 > 255)
				return -1;
			seq = read(context, A7_S2MPU08_PMIC, A7_S2MPU08_SEQ44);
			if (seq < 0 || seq > 255)
				return -1;
			state.enabled = !!(l36 & 0xc0) && !(seq & 0xf0);
		}
	}
	*out = state;
	return 0;
}

/* Two equal observations are not a firmware lock or atomic snapshot. */
static inline int s2mpu08_a7_read_state(s2mpu08_a7_read_byte read,
		void *context, unsigned int rail, struct s2mpu08_a7_state *out)
{
	struct s2mpu08_a7_state a, b;

	if (!out || s2mpu08_a7_sample_state(read, context, rail, &a) ||
	    s2mpu08_a7_sample_state(read, context, rail, &b))
		return -1;
	if (a.revision != b.revision || a.selector != b.selector ||
	    a.enabled != b.enabled)
		return -1;
	*out = b;
	return 0;
}
#endif
