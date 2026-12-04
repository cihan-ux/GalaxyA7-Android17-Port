#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Add the SM-A750F legacy Samsung DTBH section to an AOSP boot v0 image."""

import argparse
import hashlib
import os
import struct
import tempfile
from pathlib import Path


PAGE_SIZE = 2048
BOOT_LIMIT = 33_554_432
SAMSUNG_TRAILER = b"SEANDROIDENFORCE"
DTBH_HEADER = struct.Struct("<4sII")
DTBH_ENTRY = struct.Struct("<8I")
DTBH_A7_REFERENCE_SELECTOR = (7885, 20646, 0x217584DA)
DTBH_A7_REVISION_RANGES = ((0, 0), (1, 2), (3, 255))
BOOT_ID_OFFSET = 576
DT_SIZE_OFFSET = 40


def round_to_page(size):
    return (size + PAGE_SIZE - 1) // PAGE_SIZE * PAGE_SIZE


def validate_dtbh(dtbh, *, require_all_revisions=False):
    if len(dtbh) < PAGE_SIZE or len(dtbh) % PAGE_SIZE:
        raise ValueError("Samsung DTBH must be page aligned")
    magic, version, count = DTBH_HEADER.unpack_from(dtbh)
    table_end = DTBH_HEADER.size + count * DTBH_ENTRY.size
    if magic != b"DTBH" or version != 2 or not count or table_end > PAGE_SIZE:
        raise ValueError("Expected a Samsung DTBH v2 table")
    ranges = []
    revisions = []
    payloads = set()
    for index in range(count):
        entry = DTBH_ENTRY.unpack_from(dtbh, DTBH_HEADER.size + index * DTBH_ENTRY.size)
        first_rev, last_rev, offset, size = entry[3:7]
        end = offset + size
        if (entry[:3] != DTBH_A7_REFERENCE_SELECTOR or first_rev > last_rev or
                offset < PAGE_SIZE or offset % PAGE_SIZE or size < 40 or
                size % PAGE_SIZE or end > len(dtbh)):
            raise ValueError("DTBH entry has an unexpected selector, revision or range")
        fdt_magic, fdt_size = struct.unpack_from(">II", dtbh, offset)
        if fdt_magic != 0xD00DFEED or not 40 <= fdt_size <= size:
            raise ValueError("DTBH entry does not contain a complete FDT")
        ranges.append((offset, end))
        revisions.append((first_rev, last_rev))
        payloads.add(hashlib.sha256(memoryview(dtbh)[offset:offset + fdt_size]).digest())
    ranges.sort()
    if any(left[1] > right[0] for left, right in zip(ranges, ranges[1:])):
        raise ValueError("DTBH device-tree ranges overlap")
    if require_all_revisions:
        if tuple(sorted(revisions)) != DTBH_A7_REVISION_RANGES:
            raise ValueError("A7 DTBH must contain exactly revision ranges 0..0, 1..2 and 3..255")
        if len(payloads) != len(DTBH_A7_REVISION_RANGES):
            raise ValueError("A7 DTBH must contain three distinct FDT payloads; no duplicated lab DTBs")


def pack_boot(image, dtbh, partition_size=BOOT_LIMIT, *, require_all_revisions=False):
    total = len(image) + len(dtbh) + len(SAMSUNG_TRAILER)
    if total > partition_size:
        raise ValueError(f"Packed boot image would be {total} bytes, limit is {partition_size}")
    if len(image) < PAGE_SIZE or image[:8] != b"ANDROID!":
        raise ValueError("Expected an AOSP boot image")
    kernel_size, _, ramdisk_size, _, second_size, _, _, page, version = (
        struct.unpack_from("<9I", image, 8)
    )
    ramdisk_offset = PAGE_SIZE + round_to_page(kernel_size)
    if (page != PAGE_SIZE or version != 0 or second_size or not ramdisk_size or
            len(image) != ramdisk_offset + round_to_page(ramdisk_size)):
        raise ValueError("Expected an unsigned AOSP boot v0 image with A7 page size")
    if kernel_size < 64 or image[PAGE_SIZE + 56:PAGE_SIZE + 60] != b"ARM\x64":
        raise ValueError("Expected an uncompressed ARM64 kernel Image")
    validate_dtbh(dtbh, require_all_revisions=require_all_revisions)

    # The legacy Samsung SHA-1 ID covers each payload and its LE32 length.
    digest = hashlib.sha1()
    for offset, size in ((PAGE_SIZE, kernel_size), (ramdisk_offset, ramdisk_size), (0, 0)):
        digest.update(memoryview(image)[offset:offset + size])
        digest.update(struct.pack("<I", size))
    digest.update(dtbh)
    digest.update(struct.pack("<I", len(dtbh)))

    header = bytearray(image[:PAGE_SIZE])
    struct.pack_into("<I", header, DT_SIZE_OFFSET, len(dtbh))
    header[BOOT_ID_OFFSET:BOOT_ID_OFFSET + 32] = digest.digest().ljust(32, b"\0")
    return bytes(header) + image[PAGE_SIZE:] + dtbh + SAMSUNG_TRAILER


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot_v0", type=Path)
    parser.add_argument("dtbh", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--partition-size", type=int, default=BOOT_LIMIT)
    parser.add_argument("--require-all-revisions", action="store_true",
                        help="Require exact A7 reference revision coverage and distinct FDTs")
    args = parser.parse_args()
    try:
        if args.output.resolve() in {args.boot_v0.resolve(), args.dtbh.resolve()}:
            raise ValueError("Output must differ from both inputs")
        if (args.boot_v0.stat().st_size + args.dtbh.stat().st_size +
                len(SAMSUNG_TRAILER) > args.partition_size):
            raise ValueError(f"Packed boot image exceeds the {args.partition_size}-byte limit")
        packed = pack_boot(args.boot_v0.read_bytes(), args.dtbh.read_bytes(),
                           args.partition_size,
                           require_all_revisions=args.require_all_revisions)
        with tempfile.NamedTemporaryFile(dir=args.output.parent) as output:
            output.write(packed)
            output.flush()
            os.link(output.name, args.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
