// SPDX-License-Identifier: GPL-2.0-only
/* Unregistered, read-only regulator API. No platform driver or caller. */
#include <linux/regulator/driver.h>
#include "s2mpu08-a7-mmio-query-lab.h"

#define A7_RAIL_READ_TIMEOUT_MS 150U

static int mmio_query(struct regulator_dev *rdev, struct s2mpu08_a7_state *state)
{
	struct a7_acpm_mmio_session *session = rdev_get_drvdata(rdev);
	unsigned int rail;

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
	return s2mpu08_a7_mmio_state(session, rail, A7_RAIL_READ_TIMEOUT_MS, state);
}

static int mmio_voltage_sel(struct regulator_dev *rdev)
{
	struct s2mpu08_a7_state state;
	int ret = mmio_query(rdev, &state);

	return ret ? ret : (int)state.selector;
}

static int mmio_enabled(struct regulator_dev *rdev)
{
	struct s2mpu08_a7_state state;
	int ret = mmio_query(rdev, &state);

	return ret ? ret : (int)state.enabled;
}

/* Never registered. 150 ms is a provisional per-message lab policy. */
const struct regulator_ops s2mpu08_a7_mmio_readonly_lab_ops = {
	.list_voltage = regulator_list_voltage_linear,
	.map_voltage = regulator_map_voltage_linear,
	.get_voltage_sel = mmio_voltage_sel,
	.is_enabled = mmio_enabled,
};
