#!/usr/bin/env python3
"""Offline A7 boot-contract report. Never builds, signs, flashes or writes a boot image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

try:
    from .inspect_a7_stock_boot import split_boot, PAGE, LIMIT
except ImportError:
    from inspect_a7_stock_boot import split_boot, PAGE, LIMIT

FACTORY = Path(__file__).resolve().parents[1] / "config/a7-stock-boot-memory-reference.json"
DTB_LIMIT = 2 * 1024 * 1024


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def padded(n, alignment=PAGE):
    require(isinstance(n, int) and n >= 0, "invalid file size")
    return (n + alignment - 1) // alignment * alignment


def read_regular(path, maximum):
    require(path.is_file(), "input must be a regular file (no device or partition)")
    require(0 < path.stat().st_size <= maximum, "input exceeds accepted size")
    with path.open("rb") as stream:
        data = stream.read(maximum + 1)
    require(0 < len(data) <= maximum, "invalid input size")
    return data


def arm64_image(data):
    """Parse the Linux arm64 boot protocol's 64-byte uncompressed Image header."""
    require(len(data) >= 64 and data[56:60] == b"ARM\x64", "invalid ARM64 Image magic")
    offset, effective, flags, r2, r3, r4 = struct.unpack_from("<6Q", data, 8)
    pe_offset = struct.unpack_from("<I", data, 60)[0]
    require(effective >= len(data) and effective < 1 << 48, "invalid effective Image size")
    require(offset < 1 << 48, "invalid text_offset")
    require(flags & ~0xf == 0 and not any((r2, r3, r4)), "reserved Image header fields set")
    require(flags & 1 == 0 and (flags >> 1) & 3 == 1, "expected little-endian 4 KiB Image")
    require(not pe_offset or pe_offset < len(data), "PE offset outside image")
    return {"file_bytes": len(data), "text_offset_hex": hex(offset),
            "effective_image_bytes": effective, "flags_hex": hex(flags),
            "page_bytes": 4096, "little_endian": True,
            "placement_bit": (flags >> 3) & 1, "pe_header_offset": pe_offset,
            "sha256": hashlib.sha256(data).hexdigest()}


def dtb_header(data):
    require(40 <= len(data) <= DTB_LIMIT, "DTB must be within 2 MiB")
    magic, total, off_struct, off_strings, off_rsv, version, last, _, strsize, structsize = struct.unpack_from(">10I", data)
    require(magic == 0xd00dfeed and total == len(data), "invalid DTB magic or length")
    require(version == 17 and last <= 17, "unexpected FDT version")
    require(40 <= off_rsv and off_rsv % 8 == 0 and off_rsv + 16 <= off_struct,
            "invalid FDT reservation table")
    require(off_struct % 4 == 0 and off_struct + structsize <= off_strings <= total and
            off_strings + strsize <= total and structsize >= 4, "invalid FDT block geometry")
    return {"file_bytes": total, "required_load_alignment": 8,
            "sha256": hashlib.sha256(data).hexdigest()}


def factory_geometry(ref):
    require(ref.get("boot_ready") is False, "invalid factory research reference")
    offset, dt_size, length = (ref[k] for k in ("dtbh_offset", "header_dt_size", "boot_bytes"))
    require(offset >= PAGE and offset % PAGE == 0 and dt_size >= PAGE and dt_size % PAGE == 0 and
            offset + dt_size <= length <= LIMIT, "invalid factory container")
    rows = sorted(ref["entries"], key=lambda e: e["offset"])
    require(ref["selector"] == {"chip": 7885, "platform": 20646, "subtype": "0x217584da"},
            "unexpected stock selector")
    require([(e["revision_start"], e["revision_end"]) for e in rows] == [(0, 0), (1, 2), (3, 255)],
            "unexpected stock revision ranges")
    limit = offset + PAGE
    for row in rows:
        start, count = row["offset"], row["fdt_bytes"]
        require(start == limit and 40 <= count <= DTB_LIMIT, "invalid stock DTBH payload extent")
        limit = start + padded(count)
    require(limit == offset + dt_size, "DTBH size does not match entries")
    return {"boot_bytes": length, "page_bytes": PAGE, "dtbh_offset": offset,
            "dtbh_bytes": dt_size, "trailing_bytes": length - limit,
            "revision_5_factory_range": [3, 255], "stock_load_addresses": None}


def candidate_report(image, dtb, initrd, factory):
    parsed = arm64_image(image)
    tree = dtb_header(dtb)
    require(len(initrd) >= 18 and initrd[:3] == b"\x1f\x8b\x08" and initrd[3] & 0xe0 == 0,
            "expected gzip initramfs from previously checked archive")
    stock = factory_geometry(factory)
    # Pure size arithmetic, not boot.img generation or validation of physical RAM.
    # One research DTB is NOT a production multi-revision DTBH replacement.
    dt_offset = PAGE + padded(len(image)) + padded(len(initrd))
    projected_size = dt_offset + PAGE + padded(len(dtb))
    return {"source": "offline structural comparison only", "image": parsed,
            "dtb": tree, "initramfs_bytes": len(initrd),
            "initramfs_sha256": hashlib.sha256(initrd).hexdigest(),
            "factory": stock,
            "hypothetical_single_dtb_file_bytes_unsigned": projected_size,
            "fits_factory_file_byte_count": projected_size <= stock["boot_bytes"],
            "boot_ready": False,
            "blockers": ["actual stock header load addresses and kernel encoding not collected",
                         "Samsung bootloader format/DTBH handoff and decompression unknown",
                         "live dynamic and FDT-header reservations unresolved",
                         "image_size is runtime RAM extent; physical loading not checked",
                         "no proven observable console or recovery/restore procedure"]}


def encoding(data):
    if len(data) >= 64 and data[56:60] == b"ARM\x64":
        return "uncompressed ARM64 Image"
    for prefix, name in ((b"\x1f\x8b\x08", "gzip"),
                         (b"\x02\x21\x4c\x18", "legacy lz4"),
                         (b"\x04\x22\x4d\x18", "lz4 frame"),
                         (b"\xfd7zXZ\x00", "xz")):
        if data.startswith(prefix):
            return name
    return "unknown"


def stock_header_report(data, reference):
    offset, size, entries = split_boot(data)
    kernel, kernel_addr, rd, rd_addr, second, second_addr, tags, page, declared = struct.unpack_from("<9I", data, 8)
    digest = hashlib.sha256(data).hexdigest()
    return {"source": "offline regular boot file header only; not actual runtime placement",
            "matches_factory_reference_sha256": digest == reference.get("boot_sha256"),
            "boot_bytes": len(data), "boot_sha256": digest,
            "kernel_bytes": kernel, "kernel_load_field": hex(kernel_addr),
            "kernel_payload_encoding": encoding(data[page:page+kernel]),
            "ramdisk_bytes": rd, "ramdisk_load_field": hex(rd_addr),
            "second_bytes": second, "second_load_field": hex(second_addr),
            "tags_address_field": hex(tags), "page_bytes": page,
            "dtbh_offset": offset, "dtbh_bytes": size, "header_dt_size": declared,
            "trailing_bytes": len(data) - offset - size if size else None,
            "revision_entries": [{k: meta[k] for k in ("chip", "platform", "subtype", "revision_start", "revision_end", "fdt_bytes")}
                                 for meta, payload in entries],
            "boot_ready": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    c = sub.add_parser("candidate", help="report on separate uncompressed Image, DTB and CPIO")
    c.add_argument("--image", type=Path, required=True)
    c.add_argument("--dtb", type=Path, required=True)
    c.add_argument("--initramfs", type=Path, required=True)
    s = sub.add_parser("stock-header", help="read metadata from a local regular boot backup, no extraction")
    s.add_argument("boot", type=Path)
    for child in (c, s):
        child.add_argument("--factory-reference", type=Path, default=FACTORY)
    args = parser.parse_args()
    try:
        reference = json.loads(read_regular(args.factory_reference, 65536))
        if args.command == "candidate":
            report = candidate_report(read_regular(args.image, LIMIT),
                                      read_regular(args.dtb, DTB_LIMIT),
                                      read_regular(args.initramfs, LIMIT), reference)
        else:
            report = stock_header_report(read_regular(args.boot, LIMIT), reference)
        print(json.dumps(report, indent=2))
    except (OSError, ValueError, KeyError, TypeError, struct.error) as exc:
        parser.exit(1, f"Offline boot contract rejected: {exc}\n")


if __name__ == "__main__":
    main()
