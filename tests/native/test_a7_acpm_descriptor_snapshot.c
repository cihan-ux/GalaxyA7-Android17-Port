/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "exynos7885-acpm-descriptor-snapshot-lab.h"

static unsigned char a[A7_ACPM_SRAM_BYTES], b[A7_ACPM_SRAM_BYTES];

static void put(unsigned char *data, unsigned int offset, unsigned int value)
{
	data[offset] = (unsigned char)value;
	data[offset + 1] = (unsigned char)(value >> 8);
	data[offset + 2] = (unsigned char)(value >> 16);
	data[offset + 3] = (unsigned char)(value >> 24);
}

static void fixture(void)
{
	const unsigned int base = 0x900U + 2U * 72U;
	memset(a, 0, sizeof(a));
	put(a, A7_ACPM_INITDATA_OFFSET + 8U, 0x900U);
	put(a, A7_ACPM_INITDATA_OFFSET + 24U, 4U);
	put(a, base, 2U);               /* A7 PMIC channel ID */
	put(a, base + 12U, 1U);         /* TYPE_QUEUE */
	put(a, base + 16U, 0x100U);     /* APM RX rear */
	put(a, base + 20U, 0x104U);     /* APM RX front */
	put(a, base + 24U, 0x200U);     /* APM RX base = AP TX */
	put(a, base + 40U, 0x108U);     /* APM TX rear */
	put(a, base + 44U, 0x10cU);     /* APM TX front */
	put(a, base + 48U, 0x400U);     /* APM TX base = AP RX */
	put(a, base + 52U, 4U);        /* ring depth */
	put(a, base + 56U, 16U);       /* message length */
	put(a, base + 68U, 1U);        /* polling */
	put(a, 0x100U, 1U);
	put(a, 0x104U, 2U);
	put(a, 0x108U, 0U);
	put(a, 0x10cU, 1U);
	memcpy(b, a, sizeof(a));
}

static void rejected(struct a7_acpm_descriptor_snapshot *out)
{
	struct a7_acpm_descriptor_snapshot before = *out;
	assert(a7_acpm_snapshot_pmic_descriptor(a, b, sizeof(a), out) == -1);
	assert(memcmp(out, &before, sizeof(before)) == 0);
}

struct test_reader {
	unsigned int words_read;
	unsigned int allow_payload;
	unsigned int payload_reads;
	unsigned int mutate_after_payload;
};

static unsigned int read_word(void *source, unsigned int view,
			      unsigned int offset)
{
	struct test_reader *reader = source;
	const unsigned char *data = view ? b : a;
	const unsigned int base = 0x900U + 2U * 72U;

	assert(view <= 1U && offset % 4U == 0U);
	assert((offset >= A7_ACPM_INITDATA_OFFSET &&
		offset < A7_ACPM_INITDATA_OFFSET + 28U) ||
	       (offset >= base && offset < base + 72U) ||
	       (offset >= 0x100U && offset < 0x110U) ||
	       (reader->allow_payload && offset >= 0x400U && offset < 0x440U));
	if (offset >= 0x400U && offset < 0x440U) {
		reader->payload_reads++;
		if (reader->mutate_after_payload && reader->payload_reads == 8U) {
			put(a, 0x10cU, 2U);
			put(b, 0x10cU, 2U);
		}
	}
	reader->words_read++;
	return (unsigned int)data[offset] |
	       ((unsigned int)data[offset + 1U] << 8) |
	       ((unsigned int)data[offset + 2U] << 16) |
	       ((unsigned int)data[offset + 3U] << 24);
}

static void check_word_reader(void)
{
	struct a7_acpm_descriptor_snapshot out, before;
	struct test_reader reader = {0};
	const unsigned int base = 0x900U + 2U * 72U;

	fixture();
	assert(a7_acpm_read_pmic_descriptor(read_word, &reader, sizeof(a), &out) == 0);
	assert(reader.words_read == 2U * (7U + 18U + 4U));
	assert(out.ap_tx_front == 2U && out.ap_rx_front == 1U);
	before = out;

	/* Reject a pointer disagreement before accessing the descriptor. */
	reader.words_read = 0;
	put(b, A7_ACPM_INITDATA_OFFSET + 8U, 0x800U);
	assert(a7_acpm_read_pmic_descriptor(read_word, &reader, sizeof(a), &out) == -1);
	assert(reader.words_read <= 14U);

	/* Even matching pointers may not send reads into the prefix itself. */
	reader.words_read = 0;
	put(a, A7_ACPM_INITDATA_OFFSET + 8U, A7_ACPM_INITDATA_OFFSET);
	put(b, A7_ACPM_INITDATA_OFFSET + 8U, A7_ACPM_INITDATA_OFFSET);
	assert(a7_acpm_read_pmic_descriptor(read_word, &reader, sizeof(a), &out) == -1);
	assert(reader.words_read == 14U);

	/* Reject an index pointing into queue payload before reading that word. */
	fixture();
	reader.words_read = 0;
	put(a, base + 16U, 0x200U);
	put(b, base + 16U, 0x200U);
	assert(a7_acpm_read_pmic_descriptor(read_word, &reader, sizeof(a), &out) == -1);
	assert(reader.words_read == 2U * (7U + 18U));
	assert(memcmp(&before, &out, sizeof(out)) == 0);
}

static void check_single_rx(void)
{
	struct a7_acpm_descriptor_snapshot expected;
	struct a7_acpm_rx_observation out, saved;
	struct test_reader reader = {0};
	unsigned int i;

	fixture();
	assert(a7_acpm_read_pmic_descriptor(read_word, &reader, sizeof(a), &expected) == 0);
	memset(&out, 0x5a, sizeof(out));
	saved = out;
	/* Acquisition is idle-only: do not even sample an unexpected payload. */
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 1, &out) == -1);
	assert(reader.payload_reads == 0 && memcmp(&out, &saved, sizeof(out)) == 0);

	/* Wrapped one-entry RX ring: sample exactly four words twice. */
	put(a, 0x108U, 3U); put(a, 0x10cU, 0U);
	for (i = 0; i < 4; i++) put(a, 0x430U + i * 4U, 0x11223300U + i);
	memcpy(b, a, sizeof(a));
	reader.allow_payload = 1;
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 0, &out) == 0);
	assert(out.has_frame == 1 && reader.payload_reads == 8);
	assert(out.snapshot.ap_rx_rear == 3 && out.snapshot.ap_rx_front == 0);
	for (i = 0; i < 4; i++) assert(out.frame[i] == 0x11223300U + i);
	saved = out;

	/* A torn payload, multi-entry queue or changed geometry is rejected. */
	put(b, 0x430U, 0);
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 0, &out) == -1);
	assert(memcmp(&out, &saved, sizeof(out)) == 0);
	fixture(); put(a, 0x10cU, 2U); memcpy(b, a, sizeof(a));
	reader.payload_reads = 0;
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 0, &out) == -1);
	assert(reader.payload_reads == 0);
	fixture(); put(a, 0x990U + 48U, 0x500U); memcpy(b, a, sizeof(a));
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 0, &out) == -1);
	assert(reader.payload_reads == 0);

	/* Detect movement after payload was observed, not just torn words. */
	fixture(); reader.mutate_after_payload = 1; reader.payload_reads = 0;
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 0, &out) == -1);
	assert(reader.payload_reads == 8 && memcmp(&out, &saved, sizeof(out)) == 0);

	fixture(); put(a, 0x10cU, 0U); memcpy(b, a, sizeof(a));
	reader.payload_reads = 0; reader.mutate_after_payload = 0; reader.allow_payload = 0;
	assert(a7_acpm_read_single_rx(read_word, &reader, sizeof(a), &expected, 1, &out) == 0);
	assert(!out.has_frame && reader.payload_reads == 0);
	puts("PASS: bounded single RX observation; idle, wrap, torn data and movement guarded");
}

int main(void)
{
	check_single_rx();
	const unsigned int base = 0x900U + 2U * 72U;
	struct a7_acpm_descriptor_snapshot out, before;
	fixture();
	memset(&out, 0x5a, sizeof(out));
	assert(a7_acpm_snapshot_pmic_descriptor(a, b, sizeof(a), &out) == 0);
	assert(out.descriptor_offset == base);
	assert(out.framework.ipc_ap_max == 4U);
	assert(out.pmic_channel.id == 2U && out.pmic_channel.type == 1U);
	assert(out.layout.ap_tx_base == 0x200U && out.layout.ap_rx_base == 0x400U);
	assert(out.layout.qlen == 4U && out.layout.mlen == 16U);
	assert(out.ap_tx_rear == 1U && out.ap_tx_front == 2U);
	assert(out.ap_rx_rear == 0U && out.ap_rx_front == 1U);
	before = out;
	assert(a7_acpm_snapshot_pmic_descriptor(a, b, sizeof(a) - 1U, &out) == -1);
	assert(a7_acpm_snapshot_pmic_descriptor(NULL, b, sizeof(a), &out) == -1);
	assert(a7_acpm_snapshot_pmic_descriptor(a, a, sizeof(a), &out) == -1);
	assert(a7_acpm_snapshot_pmic_descriptor(a, NULL, sizeof(a), &out) == -1);
	assert(a7_acpm_snapshot_pmic_descriptor(a, b, sizeof(a), NULL) == -1);
	assert(memcmp(&before, &out, sizeof(out)) == 0);

	/* Mutating just the second snapshot must not publish a torn view. */
	fixture(); put(b, A7_ACPM_INITDATA_OFFSET + 24U, 5U); rejected(&out);
	fixture(); put(b, base + 56U, 20U); rejected(&out);
	fixture(); put(b, 0x104U, 3U); rejected(&out);
	/* Invalid identical snapshots must also fail. */
	fixture(); put(a, A7_ACPM_INITDATA_OFFSET + 8U, 0x1affcU);
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, A7_ACPM_INITDATA_OFFSET + 24U, 2U);
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base, 3U); memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 12U, 2U); memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 56U, 20U); memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 20U, A7_ACPM_SRAM_BYTES - 2U);
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, 0x100U, 4U); memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 52U, 1U); memcpy(b, a, sizeof(a)); rejected(&out);

	/* Every region is in-bounds, but physical overlap must fail closed. */
	fixture(); put(a, base + 40U, 0x100U); /* two index slots alias */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 48U, 0x200U); /* RX/TX rings alias */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 24U, 0x100U); /* ring overwrites indices */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 16U, 0x200U); /* index inside queue */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 24U, base); /* ring inside descriptor array */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); put(a, base + 24U, A7_ACPM_INITDATA_OFFSET); /* ring over prefix */
	memcpy(b, a, sizeof(a)); rejected(&out);
	fixture(); /* channel array overlaps firmware prefix, channel-2 still valid */
	memcpy(a + A7_ACPM_INITDATA_OFFSET + 2U * 72U, a + base, 72U);
	put(a, A7_ACPM_INITDATA_OFFSET + 8U, A7_ACPM_INITDATA_OFFSET);
	memcpy(b, a, sizeof(a)); rejected(&out);
	assert(memcmp(&before, &out, sizeof(out)) == 0);
	check_word_reader();
	puts("PASS: A7 firmware descriptor from two ordinary-RAM snapshots; bounded, stable, read-only");
	puts("NO MMIO, IRQ, mailbox, firmware write, device probe, or flashable image");
	return 0;
}
