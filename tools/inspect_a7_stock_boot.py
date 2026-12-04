#!/usr/bin/env python3
"""Inspect a local Samsung legacy boot/DTBH image. Never writes a device."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

LIMIT = 32 * 1024 * 1024
PAGE = 2048
HEADER = struct.Struct("<4sII")
ENTRY = struct.Struct("<8I")

def split_boot(data):
    if not PAGE <= len(data) <= LIMIT or data[:8] != b"ANDROID!":
        raise ValueError("not an A7-sized Android boot image")
    kernel, _, ramdisk, _, second, _, _, page, dt_size = struct.unpack_from("<9I", data, 8)
    if page != PAGE or not kernel or not ramdisk:
        raise ValueError("unexpected boot geometry")
    offset = PAGE + sum((n + PAGE - 1) // PAGE * PAGE for n in (kernel, ramdisk, second))
    if offset + PAGE > len(data):
        raise ValueError("boot payload exceeds file")
    magic, version, count = HEADER.unpack_from(data, offset)
    if magic != b"DTBH" or version != 2 or not 1 <= count <= 32:
        raise ValueError("no supported DTBH v2 at calculated payload boundary")
    if HEADER.size + count * ENTRY.size > PAGE:
        raise ValueError("DTBH table exceeds header page")
    end_limit = offset + dt_size if dt_size else len(data)
    if end_limit > len(data) or end_limit < offset + PAGE:
        raise ValueError("invalid boot DT size")
    entries = []
    used = []
    for i in range(count):
        chip, platform, subtype, lo, hi, start, size, _ = ENTRY.unpack_from(
            data, offset + HEADER.size + i * ENTRY.size)
        end = offset + start + size
        if (chip != 7885 or lo > hi or hi > 255 or start < PAGE or
                start % PAGE or size < 40 or size % PAGE or end > end_limit):
            raise ValueError("invalid DTBH entry")
        magic, total = struct.unpack_from(">II", data, offset + start)
        if magic != 0xd00dfeed or not 40 <= total <= size:
            raise ValueError("invalid FDT header")
        if any(start < right and left < start + size for left, right in used):
            raise ValueError("overlapping DTBH payloads")
        used.append((start, start + size))
        payload = data[offset + start:offset + start + total]
        entries.append(({"chip": chip, "platform": platform, "subtype": hex(subtype),
                         "revision_start": lo, "revision_end": hi,
                         "offset": offset + start, "fdt_bytes": total,
                         "sha256": hashlib.sha256(payload).hexdigest()}, payload))
    return offset, dt_size, entries

def header_reservations(data):
    magic, total, off_struct, off_strings, off_rsv = struct.unpack_from(">5I", data)
    if magic != 0xd00dfeed or total != len(data):
        raise ValueError("invalid FDT")
    limit = min(off_struct, off_strings, total)
    if off_rsv < 40 or off_rsv % 8 or off_rsv + 16 > limit:
        raise ValueError("invalid FDT reservation map")
    result = []
    for pos in range(off_rsv, limit - 15, 16):
        addr, size = struct.unpack_from(">QQ", data, pos)
        if addr == size == 0:
            return result
        if not size or addr + size > 1 << 64:
            raise ValueError("invalid FDT reservation range")
        result.append({"start": hex(addr), "size_bytes": size})
    raise ValueError("unterminated FDT reservation map")

def inspect(path):
    def get(*args):
        p = subprocess.run(["fdtget", *args], check=True, capture_output=True,
                           text=True, timeout=10)
        return p.stdout.strip()
    def names(node):
        return get("-l", str(path), node).splitlines()
    def props(node):
        return get("-p", str(path), node).splitlines()
    def nums(node, prop):
        return [int(x, 16) for x in get("-t", "x", str(path), node, prop).split()]
    def one(node, prop):
        n = nums(node, prop)
        if len(n) != 1 or n[0] not in (1, 2):
            raise ValueError("unsupported cell width")
        return n[0]
    def combine(n):
        if not n or len(n) > 2 or any(not 0 <= x <= 0xffffffff for x in n):
            raise ValueError("invalid cells")
        v = 0
        for x in n:
            v = (v << 32) | x
        return v
    def reg(node, a, s):
        n = nums(node, "reg")
        if not n or len(n) % (a + s):
            raise ValueError("malformed reg cells")
        result = []
        for i in range(0, len(n), a+s):
            start, size = combine(n[i:i+a]), combine(n[i+a:i+a+s])
            if start + size > 1 << (32*a):
                raise ValueError("range overflows")
            result.append({"start": hex(start), "size_bytes": size})
        return result
    root = names("/")
    a, s = one("/", "#address-cells"), one("/", "#size-cells")
    memory = {}
    for n in root:
        if n == "memory" or n.startswith("memory@"):
            node = "/" + n
            memory[n] = reg(node, a, s)
    reserved = {}
    parent = "/reserved-memory"
    if "reserved-memory" in root:
        a, s = one(parent, "#address-cells"), one(parent, "#size-cells")
        for n in names(parent):
            node = parent + "/" + n
            p = props(node)
            item = {}
            if "reg" in p:
                item["ranges"] = reg(node, a, s)
            if "size" in p:
                item["dynamic_size_bytes"] = combine(nums(node, "size"))
            if "status" in p:
                item["status"] = get("-t", "s", str(path), node, "status")
            if "no-map" in p:
                item["no_map"] = True
            if "reusable" in p:
                item["reusable"] = True
            reserved[n] = item
    return {"memory": memory, "reserved_memory": reserved,
            "header_reservations": header_reservations(path.read_bytes())}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("boot", type=Path)
    p.add_argument("--output-dir", type=Path, required=True)
    args = p.parse_args()
    try:
        if args.boot.stat().st_size > LIMIT:
            raise ValueError("boot exceeds limit")
        data = args.boot.read_bytes()
        offset, declared, entries = split_boot(data)
        if args.output_dir.exists():
            raise ValueError("output directory exists; choose another")
        report = {"source": "offline factory boot image, not live RAM",
                  "boot_sha256": hashlib.sha256(data).hexdigest(),
                  "boot_bytes": len(data), "dtbh_offset": offset,
                  "header_dt_size": declared, "entries": [], "boot_ready": False}
        with tempfile.TemporaryDirectory() as tmp:
            for i, (meta, payload) in enumerate(entries):
                path = Path(tmp) / ("entry-%02d.dtb" % i)
                path.write_bytes(payload)
                meta.update(inspect(path))
                report["entries"].append(meta)
            args.output_dir.mkdir()
            for path in Path(tmp).glob("*.dtb"):
                (args.output_dir / path.name).write_bytes(path.read_bytes())
            (args.output_dir / "memory-report.json").write_text(json.dumps(report, indent=2)+"\n")
        print("Extracted", len(entries), "DTBs. Factory evidence only; not bootable output.")
    except (OSError, ValueError, struct.error, subprocess.SubprocessError) as error:
        p.exit(1, "Inspection failed: " + str(error) + "\n")

if __name__ == "__main__":
    main()
