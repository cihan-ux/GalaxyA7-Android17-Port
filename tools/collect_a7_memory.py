#!/usr/bin/env python3
"""Read only selected live DT memory properties via USB ADB; no raw dump or root."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = "/proc/device-tree"
MAX_PROPERTY = 4096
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
            "status": "unknown"}
    try:
        props = list_names(ls(path))
        if "status" not in props:
            item["status"] = "absent"
        else:
            status = read(path + "/status")
            if status in (b"okay\0", b"ok\0", b"disabled\0", b"reserved\0"):
                item["status"] = status[:-1].decode("ascii")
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

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--adb", default="adb")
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
        report = collect(read, ls)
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
