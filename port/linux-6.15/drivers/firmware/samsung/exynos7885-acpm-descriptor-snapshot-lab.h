/* SPDX-License-Identifier: GPL-2.0-only */
/* A7 ACPM: two matching observations of each bounded firmware field. */
#ifndef A7_ACPM_DESCRIPTOR_SNAPSHOT_LAB_H
#define A7_ACPM_DESCRIPTOR_SNAPSHOT_LAB_H

#include "exynos7885-acpm-sram-abi-lab.h"

#define A7_ACPM_DESCRIPTOR_SNAPSHOT_ERROR (-1)
#define A7_ACPM_LEGACY_QUEUE_TYPE 1U

struct a7_acpm_descriptor_snapshot {
	struct a7_legacy_framework_prefix framework;
	struct a7_legacy_ipc_channel pmic_channel;
	struct a7_acpm_queue_layout layout;
	unsigned int descriptor_offset;
	/* Indexed from the legacy APM perspective (AP TX = APM RX). */
	unsigned int ap_tx_rear;
	unsigned int ap_tx_front;
	unsigned int ap_rx_rear;
	unsigned int ap_rx_front;
};

/*
 * Read one aligned little-endian word from the given observation (0 or 1).
 * The caller owns the source and its lifetime. The decoder bounds every read
 * against size_bytes and publishes out only after every check passes.
 * Agreement is a diagnostic, not synchronization with the firmware.
 */
typedef unsigned int (*a7_acpm_read_word)(void *source,
					unsigned int view, unsigned int offset);

int a7_acpm_read_pmic_descriptor(a7_acpm_read_word read_word, void *source,
			       unsigned int size_bytes,
			       struct a7_acpm_descriptor_snapshot *out);

/*
 * first and second are independent, caller-owned, ordinary-RAM copies
 * of the entire A7 firmware SRAM window. They must NOT be MMIO pointers.
 * The caller must guarantee both copies are readable for size_bytes bytes.
 * This does not provide physical atomicity, mapping or firmware ownership.
 * On error, out is untouched.
 */
int a7_acpm_snapshot_pmic_descriptor(
	const unsigned char *first, const unsigned char *second,
	unsigned int size_bytes, struct a7_acpm_descriptor_snapshot *out);

/*
 * Sample at most one pending 16-byte AP RX entry, from a fresh descriptor
 * that must match the previously accepted channel geometry. With idle_only
 * set, reject a nonempty RX queue before touching its payload. Revalidate
 * geometry and indices after the two payload observations. No dequeue,
 * IRQ acknowledgement, synchronization or firmware ownership is implied.
 * Caller supplies serialization; failure leaves out unchanged.
 */
struct a7_acpm_rx_observation {
	struct a7_acpm_descriptor_snapshot snapshot;
	unsigned int has_frame;
	unsigned int frame[4];
};

int a7_acpm_read_single_rx(a7_acpm_read_word read_word, void *source,
	unsigned int size_bytes,
	const struct a7_acpm_descriptor_snapshot *expected,
	unsigned int idle_only, struct a7_acpm_rx_observation *out);

#endif
