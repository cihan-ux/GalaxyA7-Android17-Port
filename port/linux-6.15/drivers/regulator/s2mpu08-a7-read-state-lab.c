// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Unregistered Linux regulator API adapter for the A7 state decoder.
 * No platform binding, hardware transport, writes or regulator registration.
 */
#include <linux/errno.h>
#include <linux/mutex.h>
#include <linux/regulator/driver.h>
#include "s2mpu08-a7-read-state-lab.h"

struct s2mpu08_a7_read_context {
	struct mutex lock;
	s2mpu08_a7_read_byte read;
	void *context;
};

/* Caller must initialize lock and retain the context for every query. */
static int a7_query(struct regulator_dev *rdev, struct s2mpu08_a7_state *state)
{
	struct s2mpu08_a7_read_context *ctx = rdev_get_drvdata(rdev);
	unsigned int rail;
	int ret;

	if (!ctx || !ctx->read)
		return -EINVAL;
	switch (rdev_get_id(rdev)) {
	case S2MPU08_A7_LDO2_LEGACY_ENUM_ID:
		rail = S2MPU08_A7_LDO2_CHANNEL;
		break;
	case S2MPU08_A7_LDO35_LEGACY_ENUM_ID:
		rail = S2MPU08_A7_LDO35_CHANNEL;
		break;
	default:
		return -EINVAL;
	}
	mutex_lock(&ctx->lock);
	ret = s2mpu08_a7_read_state(ctx->read, ctx->context, rail, state);
	mutex_unlock(&ctx->lock);
	return ret ? -EIO : 0;
}

static int a7_get_voltage_sel(struct regulator_dev *rdev)
{
	struct s2mpu08_a7_state state;
	int ret = a7_query(rdev, &state);

	return ret ? ret : (int)state.selector;
}

static int a7_is_enabled(struct regulator_dev *rdev)
{
	struct s2mpu08_a7_state state;
	int ret = a7_query(rdev, &state);

	return ret ? ret : (int)state.enabled;
}

/* Separate from the existing voltage-only descriptors: never registered. */
const struct regulator_ops s2mpu08_a7_readonly_lab_ops = {
	.list_voltage = regulator_list_voltage_linear,
	.map_voltage = regulator_map_voltage_linear,
	.get_voltage_sel = a7_get_voltage_sel,
	.is_enabled = a7_is_enabled,
};
