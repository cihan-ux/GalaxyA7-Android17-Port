// SPDX-License-Identifier: GPL-2.0-only
/* Read-only SM-A750F ACPM firmware discovery. */

#include <linux/device.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include "exynos7885-acpm-descriptor-snapshot-lab.h"

#define EXYNOS7885_ACPM_SRAM_START 0x02052000

struct exynos7885_acpm_sram {
	void __iomem *base;
};

static unsigned int exynos7885_acpm_read_word(void *source,
					      unsigned int view,
					      unsigned int offset)
{
	const struct exynos7885_acpm_sram *sram = source;

	/* Each view samples the same SRAM anew. */
	return readl(sram->base + offset);
}

static int exynos7885_acpm_sram_probe(struct platform_device *pdev)
{
	struct a7_acpm_descriptor_snapshot snapshot;
	struct device *dev = &pdev->dev;
	struct exynos7885_acpm_sram sram;
	struct resource *res;

	if (!of_machine_is_compatible("samsung,a7y18lte"))
		return -ENODEV;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || res->start != EXYNOS7885_ACPM_SRAM_START ||
	    resource_size(res) != A7_ACPM_SRAM_BYTES ||
	    platform_get_resource(pdev, IORESOURCE_MEM, 1))
		return dev_err_probe(dev, -EINVAL, "unexpected ACPM SRAM resource\n");

	/* Reserve only the SRAM resource. Leave the mailbox with its owner. */
	sram.base = devm_ioremap_resource(dev, res);
	if (IS_ERR(sram.base))
		return PTR_ERR(sram.base);

	if (a7_acpm_read_pmic_descriptor(exynos7885_acpm_read_word, &sram,
					A7_ACPM_SRAM_BYTES, &snapshot))
		return dev_err_probe(dev, -EIO,
				     "invalid or unstable ACPM channel 2 descriptor\n");

	dev_info(dev, "ACPM channel 2 descriptor accepted (depth %u, entry %u bytes)\n",
		 snapshot.layout.qlen, snapshot.layout.mlen);
	return 0;
}

static const struct of_device_id exynos7885_acpm_sram_of_match[] = {
	{ .compatible = "samsung,exynos7885-acpm-sram-probe" },
	{ }
};

static struct platform_driver exynos7885_acpm_sram_driver = {
	.probe = exynos7885_acpm_sram_probe,
	.driver = {
		.name = "exynos7885-acpm-sram-probe",
		.of_match_table = exynos7885_acpm_sram_of_match,
	},
};
builtin_platform_driver(exynos7885_acpm_sram_driver);
