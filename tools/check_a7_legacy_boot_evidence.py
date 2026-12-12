#!/usr/bin/env python3
"""Analyze archived A7 boot evidence without generating DT or assigning new RAM."""
import argparse
import json
from pathlib import Path

try:
    from .check_a7_rev05_memory_dtb import decode_reg, load_reference, REFERENCE
except ImportError:
    from check_a7_rev05_memory_dtb import decode_reg, load_reference, REFERENCE


def require(condition, message):
    if not condition:
        raise ValueError(message)


def integer(raw, count):
    data = bytes.fromhex(raw)
    require(len(data) == 4 * count, "unexpected archived cell width")
    return int.from_bytes(data, "big")


def contains(ranges, start, end):
    return any(base <= start < end <= base + size for base, size in ranges)


def overlaps(start, end, ranges):
    return any(start < base + size and base < end for base, size in ranges)


def analyze(path=REFERENCE):
    ram, fixed = load_reference(path)
    evidence = json.loads(path.read_text())
    require(evidence["dynamic_values_available"] and not evidence["dynamic_runtime_bases_available"],
            "expected request evidence only, not resolved dynamic addresses")
    requests = evidence["dynamic_requests"]
    require(set(requests) == {"btabox_rmem", "crypto", "video_stream"}, "wrong dynamic node set")
    result = {}
    for name, item in requests.items():
        size = integer(item["size"], 1)
        align = integer(item["alignment"], 2) if "alignment" in item else None
        range_ = decode_reg(item["alloc-ranges"]) if "alloc-ranges" in item else None
        require(size > 0 and (align is None or align > 0 and align & (align-1) == 0),
                "invalid legacy size/alignment")
        result[name] = {"requested_bytes": size, "alignment_bytes": align,
                        "legacy_alignment_cells": 2 if align else None,
                        "alloc_range": {"start": hex(range_[0]), "size_bytes": range_[1]} if range_ else None,
                        "actual_allocation_address": None}
    require(sum(x["requested_bytes"] for x in result.values()) == 108 * 1024**2,
            "unexpected dynamic request total")
    legacy = evidence["archived_legacy_boot"]
    root = legacy["root_cells"]
    require(integer(root["#address-cells"], 1) == 2 and integer(root["#size-cells"], 1) == 1,
            "legacy root cell layout mismatch")
    require(integer(root["model_info-chip"], 1) == 7885 and
            [integer(root[key], 1) for key in ("model_info-hw_rev", "model_info-hw_rev_end")] == [3, 255],
            "legacy selector does not cover target rev05")
    chosen = legacy["chosen"]
    rd_start, rd_end = (integer(chosen["linux,initrd-" + key], 1) for key in ("start", "end"))
    require(contains(ram.values(), rd_start, rd_end), "archived initrd outside RAM")
    require(not overlaps(rd_start, rd_end, fixed.values()), "archived initrd conflicts with fixed regions")
    cfg = legacy["previous_kernel_config"]
    require(cfg["EXYNOS_SNAPSHOT"] and cfg["EXYNOS_SNAPSHOT_PSTORE"] and cfg["PSTORE_RAM"] and
            not cfg["EXYNOS_SNAPSHOT_MINIMIZED_MODE"] and not cfg["EXYNOS_CORESIGHT"],
            "cannot apply this legacy source model")
    # The pinned legacy exynos_ss_setup sums enabled initial items. There is
    # no separate header allocation when log_kevents is enabled. CORESIGHT
    # is off in the archive. This is a source inference, NOT a live probe.
    parts = [("log_kevents", 8*1024**2), ("log_kernel", 2*1024**2)]
    if cfg["EXYNOS_SNAPSHOT_HOOK_LOGGER"]:
        parts.append(("log_platform", 4*1024**2))
    if cfg["EXYNOS_SNAPSHOT_SFRDUMP"]:
        parts.append(("log_sfr", 4*1024**2))
    parts.append(("log_pstore", 32*1024))
    base = int(legacy["snapshot_setup_address"], 16)
    end = base + sum(size for _, size in parts)
    pstore_base = end - parts[-1][1]
    require(contains(ram.values(), base, end), "source-derived snapshot outside RAM")
    require(not overlaps(base, end, fixed.values()), "source-derived snapshot conflicts with fixed regions")
    require(not (base < rd_end and rd_start < end), "source-derived snapshot overlaps archived initrd")
    for bounds in legacy["previous_iomem"].values():
        start, stop = int(bounds["start"], 16), int(bounds["end_inclusive"], 16) + 1
        require(contains(ram.values(), start, stop), "archived kernel range outside RAM")
        require(not (base < stop and start < end), "snapshot overlaps archived kernel")
    return {
        "source": "archived evidence plus legacy driver source inference; not live-confirmed",
        "dynamic_requests": result, "dynamic_total_bytes": 108*1024**2,
        "previous_initrd": {"start": hex(rd_start), "end_exclusive": hex(rd_end), "size_bytes": rd_end-rd_start},
        "legacy_timer_declared_hz": integer(legacy["timer"]["clock-frequency"], 1),
        "legacy_snapshot": {"bootarg_base": hex(base), "source_derived_bytes": end-base,
                            "source_derived_end_exclusive": hex(end), "items": dict(parts)},
        "source_derived_ramoops": {"address": hex(pstore_base), "bytes": 32*1024,
                                    "record_size": 16*1024, "pmsg_size": 16*1024, "console_size": 0,
                                    "live_verified": False},
        "boot_ready": False,
        "missing": ["runtime ramoops parameters and reset persistence",
                    "actual dynamic allocation addresses and live FDT header reservations",
                    "new Image handoff/bootloader load fields and restore procedure"],
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=REFERENCE)
    args = parser.parse_args()
    try:
        print(json.dumps(analyze(args.reference), indent=2))
    except (OSError, ValueError, TypeError, KeyError) as error:
        parser.exit(1, f"Legacy evidence rejected: {error}\n")
