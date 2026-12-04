// SPDX-License-Identifier: GPL-2.0-only
/* Read-only SM-A750F ACPM firmware discovery. */

#include <linux/device.h>
#include <linux/errno.h>
#include <linux/io.h>
#include <linux/ioport.h>
#include <linux/mailbox_client.h>
#include <linux/ktime.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "exynos7885-acpm-descriptor-snapshot-lab.h"
#include "exynos7885-acpm-read-plan-lab.h"

#define EXYNOS7885_ACPM_SRAM_START 0x02052000
/* Diagnostic sampling budget only, not a live firmware timeout. */
#define EXYNOS7885_ACPM_SAMPLE_BUDGET_NS (150ULL * 1000000ULL)

struct exynos7885_acpm_sram {
	void __iomem *base;
	struct mbox_client client;
	struct mutex observation_lock;
	bool observation_fault;
	struct mbox_chan *pmic_channel;
	struct a7_acpm_descriptor_snapshot initial_snapshot;
};

static int exynos7885_acpm_check_mailbox(struct device *dev)
{
	struct of_phandle_args spec;
	int ret;

	if (of_count_phandle_with_args(dev->of_node, "mboxes", "#mbox-cells") != 1)
		return -EINVAL;
	ret = of_parse_phandle_with_args(dev->of_node, "mboxes", "#mbox-cells",
					 0, &spec);
	if (ret)
		return ret;
	ret = spec.args_count == 1 && spec.args[0] == A7_ACPM_PMIC_CHANNEL &&
	      of_device_is_compatible(spec.np,
			"samsung,exynos7885-acpm-mbox-prototype") ? 0 : -EINVAL;
	of_node_put(spec.np);
	return ret;
}

static void exynos7885_acpm_release_channel(void *channel)
{
	mbox_free_channel(channel);
}

static bool exynos7885_acpm_queues_empty(
			const struct a7_acpm_descriptor_snapshot *snapshot)
{
	return snapshot->ap_tx_front == snapshot->ap_tx_rear &&
	       snapshot->ap_rx_front == snapshot->ap_rx_rear;
}

/* Empty before and after is not enough: the rings could have advanced
 * during allocation. Reject any observed index movement as well.
 * Matching observations still do not provide a firmware ownership lock.
 */
static bool exynos7885_acpm_same_indices(
			const struct a7_acpm_descriptor_snapshot *before,
			const struct a7_acpm_descriptor_snapshot *after)
{
	return before->ap_tx_front == after->ap_tx_front &&
	       before->ap_tx_rear == after->ap_tx_rear &&
	       before->ap_rx_front == after->ap_rx_front &&
	       before->ap_rx_rear == after->ap_rx_rear;
}

/*
 * Exercise the request planner against the validated descriptor in ordinary
 * RAM. TOP register zero and the artificial clock are test inputs only.
 * Do not retain a pending lifecycle: nothing has been sent to firmware.
 */
static int exynos7885_acpm_check_read_plan(
			const struct a7_acpm_descriptor_snapshot *snapshot)
{
	struct a7_acpm_read_owner owner = { 0 };

	if (a7_acpm_owner_prepare(&owner, &snapshot->framework,
			&snapshot->pmic_channel, A7_ACPM_TOP_TYPE, 0,
			snapshot->ap_tx_front, snapshot->ap_tx_rear,
			snapshot->ap_rx_front, snapshot->ap_rx_rear, 0, 1))
		return -EIO;
	if (owner.generation != 1 || owner.plan.sequence != 1 ||
	    owner.phase != A7_ACPM_OWNER_PREPARED ||
	    owner.plan.channel_id != A7_ACPM_PMIC_CHANNEL)
		return -EIO;
	return 0;
}

static unsigned int exynos7885_acpm_read_word(void *source,
					      unsigned int view,
					      unsigned int offset)
{
	const struct exynos7885_acpm_sram *sram = source;

	/* Each view samples the same SRAM anew. */
	return readl(sram->base + offset);
}

/*
 * Sleepable AP-side serialization and a real monotonic elapsed-time check.
 * This bounds acceptance of a sampling attempt, not individual bus reads.
 * No firmware transaction is submitted. The lock cannot serialize APM.
 * Keep faults sticky for this driver allocation; no retry/recovery API.
 */
static int exynos7885_acpm_check_idle_locked(
			struct exynos7885_acpm_sram *sram,
			const struct a7_acpm_descriptor_snapshot *expected,
			struct a7_acpm_descriptor_snapshot *out)
{
	struct a7_acpm_rx_observation observation;
	u64 start, end;
	int ret = -EIO;

	mutex_lock(&sram->observation_lock);
	if (sram->observation_fault)
		goto unlock;
	start = ktime_get_ns();
	if (a7_acpm_read_single_rx(exynos7885_acpm_read_word, sram,
			A7_ACPM_SRAM_BYTES, expected, 1U, &observation) ||
	    observation.has_frame ||
	    !exynos7885_acpm_queues_empty(&observation.snapshot) ||
	    !exynos7885_acpm_same_indices(expected, &observation.snapshot))
		goto fault;
	ret = exynos7885_acpm_check_read_plan(&observation.snapshot);
	if (ret)
		goto fault;
	end = ktime_get_ns();
	if (end < start || end - start >= EXYNOS7885_ACPM_SAMPLE_BUDGET_NS) {
		ret = -ETIMEDOUT;
		goto fault;
	}
	*out = observation.snapshot;
	goto unlock;
fault:
	sram->observation_fault = true;
unlock:
	mutex_unlock(&sram->observation_lock);
	return ret;
}

static int exynos7885_acpm_sram_probe(struct platform_device *pdev)
{
	struct a7_acpm_descriptor_snapshot snapshot;
	struct a7_acpm_descriptor_snapshot after;
	struct device *dev = &pdev->dev;
	struct exynos7885_acpm_sram *sram;
	struct mbox_chan *channel;
	struct resource *res;
	bool claim_channel;
	int ret;

	if (!of_machine_is_compatible("samsung,a7y18lte"))
		return -ENODEV;

	claim_channel = of_device_is_compatible(dev->of_node,
			"samsung,exynos7885-acpm-pmic-channel-probe");
	if (claim_channel) {
		ret = exynos7885_acpm_check_mailbox(dev);
		if (ret)
			return dev_err_probe(dev, ret, "expected one A7 PMIC mailbox specifier\n");
	}

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || res->start != EXYNOS7885_ACPM_SRAM_START ||
	    resource_size(res) != A7_ACPM_SRAM_BYTES ||
	    platform_get_resource(pdev, IORESOURCE_MEM, 1))
		return dev_err_probe(dev, -EINVAL, "unexpected ACPM SRAM resource\n");

	sram = devm_kzalloc(dev, sizeof(*sram), GFP_KERNEL);
	if (!sram)
		return -ENOMEM;
	mutex_init(&sram->observation_lock);

	/* Reserve only the SRAM resource. Leave the mailbox with its owner. */
	sram->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(sram->base))
		return PTR_ERR(sram->base);

	if (a7_acpm_read_pmic_descriptor(exynos7885_acpm_read_word, sram,
					A7_ACPM_SRAM_BYTES, &snapshot))
		return dev_err_probe(dev, -EIO,
				     "invalid or unstable ACPM channel 2 descriptor\n");

	if (claim_channel) {
		/* Only the source-backed polling contract is in scope. */
		if (snapshot.layout.polling != 1U)
			return dev_err_probe(dev, -EOPNOTSUPP, "ACPM PMIC polling mode required\n");
		if (!exynos7885_acpm_queues_empty(&snapshot))
			return dev_err_probe(dev, -EBUSY, "ACPM PMIC queues are not idle\n");

		/* One persistent client, one fixed channel; never iterate firmware channels. */
		sram->client.dev = dev;
		sram->client.knows_txdone = true;
		channel = mbox_request_channel(&sram->client, 0);
		if (IS_ERR(channel))
			return dev_err_probe(dev, PTR_ERR(channel), "cannot claim ACPM PMIC mailbox\n");
		ret = devm_add_action_or_reset(dev, exynos7885_acpm_release_channel, channel);
		if (ret)
			return ret;

		/* No writes: fail if firmware geometry or the idle observation changed. */
		ret = exynos7885_acpm_check_idle_locked(sram, &snapshot, &after);
		if (ret)
			return dev_err_probe(dev, ret, "ACPM idle observation or planning failed\n");
		/* Publish private driver state only after all validation succeeds. */
		sram->initial_snapshot = after;
		sram->pmic_channel = channel;
		dev_info(dev, "ACPM PMIC mailbox claimed; no transaction submitted\n");
	}

	dev_info(dev, "ACPM channel 2 descriptor accepted (depth %u, entry %u bytes)\n",
		 snapshot.layout.qlen, snapshot.layout.mlen);
	return 0;
}

static const struct of_device_id exynos7885_acpm_sram_of_match[] = {
	{ .compatible = "samsung,exynos7885-acpm-sram-probe" },
	{ .compatible = "samsung,exynos7885-acpm-pmic-channel-probe" },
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
