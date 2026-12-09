/* SPDX-License-Identifier: GPL-2.0-only */
/* Execute the actual probe C with host kernel stubs; no hardware I/O. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>

#define IORESOURCE_MEM 0
#define GFP_KERNEL 0
#define EPROBE_DEFER 517
#define ERR_PTR(e) ((void *)(intptr_t)(e))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define PTR_ERR(p) ((int)(intptr_t)(p))
#define __iomem
#define dev_err_probe(dev, error, ...) (error)
#define dev_info(...) do {} while (0)
#define builtin_platform_driver(driver)

typedef uint64_t u64;
struct mutex { bool held; };
static unsigned int lock_calls, unlock_calls, clock_calls;
static u64 clock_start, clock_end;
static void mutex_init(struct mutex *lock) { lock->held = false; }
static void mutex_lock(struct mutex *lock) { assert(!lock->held); lock->held = true; lock_calls++; }
static void mutex_unlock(struct mutex *lock) { assert(lock->held); lock->held = false; unlock_calls++; }
static u64 ktime_get_ns(void) { return clock_calls++ % 2 ? clock_end : clock_start; }

struct device_node { const char *compatible; };
struct device { struct device_node *of_node; };
struct resource { unsigned long long start, end; };
struct platform_device { struct device dev; };
struct mbox_client { struct device *dev; bool knows_txdone; };
struct mbox_chan { int dummy; };
struct of_phandle_args { struct device_node *np; int args_count; unsigned int args[1]; };
struct of_device_id { const char *compatible; };
struct platform_driver {
	int (*probe)(struct platform_device *);
	struct { const char *name; const struct of_device_id *of_match_table; } driver;
};

static unsigned char ram[0x1b000];
static unsigned char before_ram[sizeof(ram)];
static struct resource resource;
static struct device_node provider;
static struct mbox_chan mailbox;
static bool machine, extra_resource;
static int mutate_on_claim;
static int cells, channel_id, specifiers, request_error, action_error;
static unsigned int requests, releases, reads, node_puts;
static void *allocation;
static struct mbox_client *saved_client;
static void (*release_action)(void *);
static void *release_arg;

static bool of_machine_is_compatible(const char *compatible)
{ return machine && !strcmp(compatible, "samsung,a7y18lte"); }
static bool of_device_is_compatible(struct device_node *node, const char *compatible)
{ return !strcmp(node->compatible, compatible); }
static int of_count_phandle_with_args(struct device_node *node, const char *p, const char *c)
{ return specifiers; }
static int of_parse_phandle_with_args(struct device_node *node, const char *p,
		const char *c, int index, struct of_phandle_args *spec)
{
	assert(index == 0);
	spec->np = &provider; spec->args_count = cells; spec->args[0] = channel_id;
	return 0;
}
static void of_node_put(struct device_node *node) { node_puts++; }
static struct resource *platform_get_resource(struct platform_device *p, int type, int index)
{ return index == 0 || extra_resource ? &resource : NULL; }
static unsigned long long resource_size(struct resource *r) { return r->end - r->start + 1; }
static void *devm_kzalloc(struct device *d, size_t size, int flags)
{ assert(!allocation); return allocation = calloc(1, size); }
static void *devm_ioremap_resource(struct device *d, struct resource *r) { return ram; }
static unsigned int readl(const void *address)
{
	unsigned int value;
	assert((const unsigned char *)address >= ram &&
	       (const unsigned char *)address + 4 <= ram + sizeof(ram));
	reads++; memcpy(&value, address, sizeof(value)); return value;
}
static void mbox_free_channel(void *channel)
{ assert(channel == &mailbox); releases++; }
static struct mbox_chan *mbox_request_channel(struct mbox_client *client, int index)
{
	assert(index == 0 && client->dev && client->knows_txdone);
	requests++; saved_client = client;
	if (request_error) return ERR_PTR(request_error);
	if (mutate_on_claim == 1) ram[0x990] = 3; /* invalid channel ID */
	if (mutate_on_claim == 2) ram[0x990 + 24 + 1] = 3; /* valid AP TX base 0x300 */
	if (mutate_on_claim == 3) { ram[0x100] = 1; ram[0x104] = 1; } /* TX idle but advanced */
	if (mutate_on_claim == 4) { ram[0x108] = 1; ram[0x10c] = 1; } /* RX idle but advanced */
	if (mutate_on_claim == 5) ram[0x10c] = 1; /* RX became nonempty */
	return &mailbox;
}
static int devm_add_action_or_reset(struct device *d, void (*action)(void *), void *arg)
{
	if (action_error) { action(arg); return action_error; }
	release_action = action; release_arg = arg; return 0;
}

#include "exynos7885-acpm-sram-probe.c"

static void put_word(unsigned int offset, unsigned int value)
{ memcpy(ram + offset, &value, 4); }
static void fixture(void)
{
	const unsigned int base = 0x900 + 2 * 72;
	memset(ram, 0, sizeof(ram));
	machine = true; extra_resource = false; mutate_on_claim = 0;
	cells = 1; channel_id = 2; specifiers = 1;
	request_error = action_error = 0;
	requests = releases = reads = node_puts = 0;
	lock_calls = unlock_calls = clock_calls = 0;
	clock_start = 1000; clock_end = 2000;
	saved_client = NULL; release_action = NULL; release_arg = NULL;
	assert(!allocation);
	provider.compatible = "samsung,exynos7885-acpm-mbox-prototype";
	resource.start = 0x02052000; resource.end = resource.start + sizeof(ram) - 1;
	put_word(0x4b80 + 8, 0x900); put_word(0x4b80 + 24, 4);
	put_word(base, 2); put_word(base + 12, 1);
	put_word(base + 16, 0x100); put_word(base + 20, 0x104);
	put_word(base + 24, 0x200); put_word(base + 40, 0x108);
	put_word(base + 44, 0x10c); put_word(base + 48, 0x400);
	put_word(base + 52, 4); put_word(base + 56, 16); put_word(base + 68, 1);
}
static void cleanup(void)
{
	/* Model driver-core devres cleanup after failure or device removal. */
	if (release_action) release_action(release_arg);
	free(allocation); allocation = NULL;
}

int main(void)
{
	struct device_node node = { "samsung,exynos7885-acpm-pmic-channel-probe" };
	struct platform_device pdev = { .dev = { .of_node = &node } };
	fixture();
	memcpy(before_ram, ram, sizeof(ram));
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == 0);
	assert(memcmp(before_ram, ram, sizeof(ram)) == 0);
	assert(requests == 1 && node_puts == 1 && reads > 0 && saved_client->dev == &pdev.dev);
	assert(saved_client == &((struct exynos7885_acpm_sram *)allocation)->client);
	assert(((struct exynos7885_acpm_sram *)allocation)->pmic_channel == &mailbox);
	assert(((struct exynos7885_acpm_sram *)allocation)->initial_snapshot.layout.qlen == 4);
	assert(lock_calls == 1 && unlock_calls == 1 && clock_calls == 2);
	{
		struct a7_acpm_descriptor_snapshot bad =
			((struct exynos7885_acpm_sram *)allocation)->initial_snapshot;
		assert(exynos7885_acpm_check_read_plan(&bad) == 0);
		bad.ap_tx_front = bad.layout.qlen;
		assert(exynos7885_acpm_check_read_plan(&bad) == -EIO);
		bad.ap_tx_front = 1; bad.ap_tx_rear = 2;
		assert(exynos7885_acpm_check_read_plan(&bad) == -EIO);
		assert(memcmp(before_ram, ram, sizeof(ram)) == 0);
	}
	cleanup(); assert(releases == 1);

	fixture(); clock_end = clock_start + EXYNOS7885_ACPM_SAMPLE_BUDGET_NS;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -ETIMEDOUT);
	{
		struct exynos7885_acpm_sram *sram = allocation;
		struct a7_acpm_descriptor_snapshot out, saved;
		unsigned int prior_reads = reads, prior_clock = clock_calls;
		memset(&out, 0xa5, sizeof(out)); saved = out;
		assert(sram->observation_fault && !sram->pmic_channel);
		assert(lock_calls == 1 && unlock_calls == 1 && clock_calls == 2);
		assert(exynos7885_acpm_check_idle_locked(sram, &saved, &out) == -EIO);
		assert(reads == prior_reads && clock_calls == prior_clock);
		assert(memcmp(&out, &saved, sizeof(out)) == 0);
		assert(lock_calls == 2 && unlock_calls == 2);
	}
	cleanup(); assert(releases == 1);

	fixture(); clock_end = clock_start - 1;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -ETIMEDOUT);
	assert(lock_calls == 1 && unlock_calls == 1);
	cleanup(); assert(releases == 1);

	fixture(); machine = false;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -ENODEV);
	assert(requests == 0 && reads == 0); cleanup();
	fixture(); specifiers = 2;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EINVAL);
	assert(requests == 0 && reads == 0); cleanup();
	fixture(); channel_id = 1;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EINVAL);
	assert(requests == 0 && reads == 0 && node_puts == 1); cleanup();
	fixture(); provider.compatible = "google,gs101-mbox";
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EINVAL);
	assert(requests == 0 && reads == 0 && node_puts == 1); cleanup();
	fixture(); extra_resource = true;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EINVAL);
	assert(requests == 0 && reads == 0); cleanup();
	fixture(); put_word(0x990, 3);
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EIO);
	assert(requests == 0); cleanup();
	fixture(); put_word(0x104, 1);
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EBUSY);
	assert(requests == 0); cleanup();
	fixture(); put_word(0x990 + 68, 0);
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EOPNOTSUPP);
	assert(requests == 0); cleanup();
	fixture(); request_error = -EPROBE_DEFER;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EPROBE_DEFER);
	assert(requests == 1); cleanup(); assert(releases == 0);
	fixture(); action_error = -ENOMEM;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -ENOMEM);
	cleanup(); assert(releases == 1);
	fixture(); mutate_on_claim = true;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EIO);
	cleanup(); assert(requests == 1 && releases == 1);
	fixture(); mutate_on_claim = 2;
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EIO);
	cleanup(); assert(requests == 1 && releases == 1);
	for (int mode = 3; mode <= 5; mode++) {
		fixture(); mutate_on_claim = mode;
		assert(exynos7885_acpm_sram_driver.probe(&pdev) == -EIO);
		assert(requests == 1);
		assert(!((struct exynos7885_acpm_sram *)allocation)->pmic_channel);
		cleanup(); assert(releases == 1);
	}
	fixture(); node.compatible = "samsung,exynos7885-acpm-sram-probe";
	assert(exynos7885_acpm_sram_driver.probe(&pdev) == 0);
	assert(requests == 0);
	assert(!((struct exynos7885_acpm_sram *)allocation)->pmic_channel);
	cleanup();
	printf("PASS: actual A7 probe executes 19 acquisition/error/cleanup cases without hardware\n");
	return 0;
}
