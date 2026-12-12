#!/usr/bin/env python3
"""Collect only selected live DT/boot evidence via USB ADB or local Android."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import struct
import sys

ROOT = "/proc/device-tree"
MAX_PROPERTY = 4096
MAX_FDT = 4 * 1024 * 1024
MAX_NODES = 512
MAX_LISTING = 64 * 1024
NODE = re.compile(r"#?[A-Za-z0-9_,.+-]{1,80}(?:@[0-9A-Fa-fxX,]{1,24})?")
KNOWN_RESERVED = {"framebuffer", "dram_test", "modem_if", "cp_ram_logging",
                  "gnss_if", "sec_debug_magic", "tima_region", "seclog_mem",
                  "wifibt_if", "abox_rmem", "btabox_rmem", "crypto", "video_stream"}

def cells(data, count):
    if data is None or count not in (1, 2) or len(data) != 4 * count:
        raise ValueError("invalid DT cell width")
    return int.from_bytes(data, "big")

def ranges(data, address_cells, size_cells):
    width = 4 * (address_cells + size_cells)
    if address_cells not in (1, 2) or size_cells not in (1, 2):
        raise ValueError("unsupported DT cell counts")
    if not data or len(data) > MAX_PROPERTY or len(data) % width:
        raise ValueError("malformed DT reg")
    result = []
    for i in range(0, len(data), width):
        start = cells(data[i:i + 4 * address_cells], address_cells)
        size = cells(data[i + 4 * address_cells:i + width], size_cells)
        if start + size > 1 << (32 * address_cells):
            raise ValueError("DT range overflows address width")
        result.append({"start": hex(start), "size_bytes": size})
    return result

def list_names(data):
    if data is None or len(data) > MAX_LISTING:
        raise ValueError("node listing unavailable")
    names = data.decode("ascii").splitlines()
    if len(names) > MAX_NODES or len(set(names)) != len(names) or any(
            not NODE.fullmatch(n) or n in (".", "..")
            for n in names):
        raise ValueError("invalid node listing")
    return names

def widths(read, path):
    a = cells(read(path + "/#address-cells"), 1)
    s = cells(read(path + "/#size-cells"), 1)
    if a not in (1, 2) or s not in (1, 2):
        raise ValueError("unsupported cell count")
    return a, s

def describe(read, ls, path, a, s, kind):
    item = {"kind": kind, "ranges": None, "dynamic_size_bytes": None,
            "status": "unknown", "no_map": None, "reusable": None,
            "alignment_bytes": None, "alignment_cells": None, "allocation_ranges": None,
            "ion_reusable": None, "ion_secure": None}
    try:
        props = list_names(ls(path))
        if "status" not in props:
            item["status"] = "absent"
        else:
            status = read(path + "/status")
            if status in (b"okay\0", b"ok\0", b"disabled\0", b"reserved\0"):
                item["status"] = status[:-1].decode("ascii")
        if kind != "memory":
            # Distinguish absent flags from unreadable/malformed properties.
            for name, key in (("no-map", "no_map"), ("reusable", "reusable"),
                              ("ion,reusable", "ion_reusable"), ("ion,secure", "ion_secure")):
                item[key] = False if name not in props else (
                    True if read(path + "/" + name) == b"" else None)
            if "alignment" in props:
                raw = read(path + "/alignment")
                # Legacy ION alignment uses two cells even with #size-cells=1.
                # Record the width as evidence; never normalize into a new DT.
                if raw is None or len(raw) not in (4, 8):
                    raise ValueError("invalid alignment width")
                item["alignment_cells"] = len(raw) // 4
                item["alignment_bytes"] = cells(raw, item["alignment_cells"])
            if "alloc-ranges" in props:
                item["allocation_ranges"] = ranges(read(path + "/alloc-ranges"), a, s)
        if kind == "memory" and read(path + "/device_type") != b"memory\0":
            raise ValueError("unverified memory node type")
        if "reg" in props:
            item["ranges"] = ranges(read(path + "/reg"), a, s)
        elif "size" in props and kind != "memory":
            item["dynamic_size_bytes"] = cells(read(path + "/size"), s)
        else:
            item["error"] = "no supported geometry"
    except (ValueError, UnicodeError):
        item["error"] = "geometry unavailable or malformed"
    return item

def collect(read, ls):
    report = {"schema": 1, "source": "live /proc/device-tree properties",
              "memory": [], "reserved": [], "selector": {}, "errors": [],
              "fdt_header_reservations": "not collected",
              "boot_ready": False}
    try:
        names = list_names(ls(ROOT))
        a, s = widths(read, ROOT)
        for name in sorted(names):
            if re.fullmatch(r"memory(?:@[0-9A-Fa-fxX]+)?", name):
                report["memory"].append(describe(read, ls, ROOT + "/" + name, a, s, "memory"))
        if not report["memory"]:
            report["errors"].append("no readable memory nodes")
        if "reserved-memory" not in names:
            report["errors"].append("reserved-memory absent from listing")
        else:
            reserved = ROOT + "/reserved-memory"
            try:
                ra, rs = widths(read, reserved)
                for name in sorted(list_names(ls(reserved))):
                    if name in ("#address-cells", "#size-cells", "ranges", "name", "compatible",
                                "phandle", "linux,phandle", "status"):
                        continue
                    kind = name.split("@")[0]
                    report["reserved"].append(describe(read, ls, reserved + "/" + name,
                        ra, rs, kind if kind in KNOWN_RESERVED else "other"))
            except (ValueError, UnicodeError):
                report["errors"].append("reserved-memory geometry unavailable")
        for prop in ("model_info-chip", "model_info-hw_rev", "model_info-hw_rev_end"):
            if prop in names:
                try:
                    report["selector"][prop] = cells(read(ROOT + "/" + prop), 1)
                except ValueError:
                    report["errors"].append(prop + " unavailable")
    except (ValueError, UnicodeError):
        report["errors"].append("root DT listing or cell widths unavailable")
    # Only positive, readable, non-disabled RAM entries are counted, not actual usable RAM.
    entries = [r for n in report["memory"] if n["status"] in ("absent", "ok", "okay")
               for r in (n["ranges"] or []) if r["size_bytes"]]
    ordered = sorted((int(r["start"], 16), r["size_bytes"]) for r in entries)
    complete = bool(report["memory"]) and not any(n.get("error") or n["status"] == "unknown"
                                                for n in report["memory"])
    overlap = any(a + s > b for (a, s), (b, _) in zip(ordered, ordered[1:]))
    report["declared_ram_bytes"] = sum(s for _, s in ordered) if complete and not overlap and ordered else None
    if overlap:
        report["errors"].append("overlapping RAM ranges")
    return report

def safe_dt_path(path):
    return (path == ROOT or path.startswith(ROOT + "/")) and all(
        NODE.fullmatch(part) and part not in (".", "..")
        for part in path[len(ROOT):].split("/") if part)


def bounded_file(path, maximum):
    try:
        with open(path, "rb") as f:
            data = f.read(maximum + 1)
        return data if len(data) <= maximum else None
    except OSError:
        return None


def local_read(path):
    return bounded_file(path, MAX_PROPERTY) if safe_dt_path(path) else None


def local_ls(path):
    if not safe_dt_path(path):
        return None
    # Directory contents never leave the process except as allowlisted geometry.
    try:
        with os.scandir(path) as entries:
            names = []
            for entry in entries:
                names.append(entry.name)
                if len(names) > MAX_NODES:
                    return None
        data = ("\n".join(sorted(names)) + "\n").encode("ascii")
        return data if len(data) <= MAX_LISTING else None
    except (OSError, UnicodeError):
        return None


def live_header_reservations(data):
    # Parse only the FDT header reservation table; never write or export raw FDT.
    if not data or not 40 <= len(data) <= MAX_FDT:
        raise ValueError("unreadable FDT")
    magic, total, off_struct, off_strings, off_rsv = struct.unpack_from(">5I", data)
    if (magic != 0xd00dfeed or total != len(data) or
            not 40 <= off_struct <= total or not 40 <= off_strings <= total or off_struct % 4):
        raise ValueError("invalid FDT header")
    limit = min(off_struct, off_strings, total)
    if off_rsv < 40 or off_rsv % 8 or off_rsv + 16 > limit:
        raise ValueError("invalid FDT reservation map")
    result = []
    for pos in range(off_rsv, limit - 15, 16):
        addr, size = struct.unpack_from(">QQ", data, pos)
        if addr == size == 0:
            return result
        if not size or addr + size > 1 << 64 or len(result) >= MAX_NODES:
            raise ValueError("invalid FDT reservation entry")
        result.append({"start": hex(addr), "size_bytes": size})
    raise ValueError("unterminated FDT reservation map")


def collect_local_boot(report, read=local_read, read_file=bounded_file, enumerate_dir=os.listdir):
    report["fdt_header_reservations"] = None
    try:
        report["fdt_header_reservations"] = live_header_reservations(
            read_file("/sys/firmware/fdt", MAX_FDT))
    except (ValueError, struct.error):
        report["errors"].append("live FDT header unavailable or malformed")
    # Numeric DT properties only. A frequency declaration is not a CNTFRQ measurement.
    timer = {}
    for name in ("clock-frequency", "interrupts"):
        value = read(ROOT + "/timer/" + name)
        if (value is not None and 0 < len(value) <= 64 and len(value) % 4 == 0 and
                (name != "clock-frequency" or len(value) == 4)):
            result = [int.from_bytes(value[i:i+4], "big") for i in range(0, len(value), 4)]
            timer[name] = result[0] if name == "clock-frequency" and len(result) == 1 else result
        else:
            timer[name] = None
    source = read_file("/sys/devices/system/clocksource/clocksource0/current_clocksource", 256)
    known = {b"arch_sys_counter", b"arch_mem_counter", b"exynos_mct", b"exynos-mct",
             b"jiffies", b"dummy_timer"}
    timer["current_clocksource"] = (source.strip().decode("ascii") if source and source.strip() in known
                                     else "unrecognized" if source else None)
    report["timer"] = timer
    chosen = {}
    for key in ("linux,initrd-start", "linux,initrd-end"):
        raw = read(ROOT + "/chosen/" + key)
        chosen[key] = hex(int.from_bytes(raw, "big")) if raw is not None and len(raw) in (4, 8) else None
    report["chosen_initrd_fields"] = chosen

    # The old platform-data ramoops probe updates these read-only parameters.
    # Do not read /dev/mem, log contents or write module parameters.
    params = {}
    for key in ("mem_address", "mem_size", "record_size", "pmsg_size", "console_size"):
        raw = read_file("/sys/module/ramoops/parameters/" + key, 128)
        value = raw.strip() if raw is not None else b""
        if re.fullmatch(rb"(?:0[xX][0-9a-fA-F]{1,16}|[0-9]{1,20})", value):
            parsed = int(value, 16 if value.lower().startswith(b"0x") else 10)
            params[key] = parsed if parsed < 1 << 64 else None
        else:
            params[key] = None
    report["ramoops_parameters"] = params

    raw = read_file("/proc/consoles", 16384)
    consoles = None
    if raw is not None:
        consoles = []
        for line in raw.splitlines():
            fields = line.split()
            if not fields:
                continue
            name = fields[0]
            consoles.append(name.decode("ascii") if re.fullmatch(
                rb"(?:ram|ttySAC[0-9]{1,2}|ttyAMA[0-9]{1,2}|ttyS[0-9]{1,2}|tty[0-9]{1,2}|hvc[0-9]{1,2})",
                name) else "other")
    # Only permitted console patterns, never raw bootargs or console content.
    report["console_names"] = consoles
    try:
        names = enumerate_dir("/sys/fs/pstore")
        report["pstore_record_types"] = {
            prefix: sum(bool(re.fullmatch(prefix + r"-ramoops(?:-[0-9]+)?", n)) for n in names)
            for prefix in ("dmesg", "console", "pmsg", "ftrace")
        }
    except OSError:
        report["pstore_record_types"] = None
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", default="adb")
    parser.add_argument("--local", action="store_true", help="read local Android proc/sys; no ADB or privilege escalation")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    def run(command, path):
        # No shell interpolation from unvalidated names. All paths derive from
        # fixed root and strict ASCII node names (or fixed property names).
        if not path.startswith(ROOT) or not re.fullmatch(r"/[A-Za-z0-9_@#.,+/-]+", path):
            return None
        # Quote '#' for Android's remote shell.
        try:
            p = subprocess.run([args.adb, "-d", "exec-out", command, "'" + path + "'"],
                               capture_output=True, timeout=10)
            return p.stdout if p.returncode == 0 and len(p.stdout) <= MAX_PROPERTY else None
        except (OSError, subprocess.TimeoutExpired):
            return None
    def read(path):
        return run("cat", path)
    def ls(path):
        if not path.startswith(ROOT) or not re.fullmatch(r"/[A-Za-z0-9_@#.,+/-]+", path):
            return None
        try:
            p = subprocess.run([args.adb, "-d", "exec-out", "ls", "-1", "'" + path + "'"],
                               capture_output=True, timeout=10)
            return p.stdout if p.returncode == 0 and len(p.stdout) <= MAX_LISTING else None
        except (OSError, subprocess.TimeoutExpired):
            return None
    try:
        if args.output.exists():
            raise ValueError("output exists")
        report = (collect_local_boot(collect(local_read, local_ls))
                  if args.local else collect(read, ls))
        fd = os.open(args.output, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        with os.fdopen(fd, "w") as f:
            json.dump(report, f, indent=2)
            f.write("\n")
    except (OSError, ValueError):
        print("Collection failed; choose a new output path.", file=sys.stderr)
        return 2
    print("Sanitized DT memory report saved; review before sharing. No device writes.")
    return 0 if report["declared_ram_bytes"] is not None else 1

if __name__ == "__main__":
    sys.exit(main())
