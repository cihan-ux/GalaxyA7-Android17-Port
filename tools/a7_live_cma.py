"""A7 2026-12-17 debugfs CMA observations. Never emit boot reservations."""
import json
import unittest
import sys
from check_a7_legacy_boot_evidence import analyze, contains, overlaps
from check_a7_rev05_memory_dtb import load_reference

# base_pfn, count. 4 KiB pages on the measured kernel.
OBSERVED = {"cma-2": (9422848, 5120), "crypto": (9428992, 8192),
            "video_stream": (986112, 18432)}
# memblock/reserved lines 17 and 57, converted to exclusive ends.
BLOCKS = [(0xf0c00000, 0x100000000), (0x8fc7ddfd0, 0x900000000)]


def check(rows):
    ram, fixed = load_reference()
    requests = analyze()["dynamic_requests"]
    excluded = list(fixed.values()) + [(0xe0000000, 0xd00000), (0x91200000, 0x1208000)]
    spans = {}
    if set(rows) != set(OBSERVED):
        raise ValueError("unexpected CMA names")
    for name, (pfn, pages) in rows.items():
        base, size = pfn * 4096, pages * 4096
        end = base + size
        if not contains(ram.values(), base, end) or overlaps(base, end, excluded):
            raise ValueError("out of RAM or overlap: " + name)
        if not any(lo <= base < end <= hi for lo, hi in BLOCKS):
            raise ValueError("outside observed memblock ranges")
        if name in requests:
            req = requests[name]
            if size != req["requested_bytes"] or base % req["alignment_bytes"]:
                raise ValueError("request mismatch")
            limit = req["alloc_range"]
            if limit:
                lo = int(limit["start"], 16)
                if not lo <= base < end <= lo + limit["size_bytes"]:
                    raise ValueError("outside alloc-ranges")
        spans[name] = {"base": hex(base), "end_exclusive": hex(end),
                       "bytes": size, "named_request": name in requests}
        excluded.append((base, size))
    return {"observed": spans, "btabox_rmem_base": None, "boot_ready": False}


# /proc/memsize/reserved v1: leading rows in descending base order
# per mm/memblock.c __rmem_reg_cmp at 6020dfa8315134187f07ca903c9d2ed7ee0256f5.
PREFIX = (("crypto", 32768), ("btabox_rmem", 4096), ("default_CMA", 20480))


def correlate(rows=OBSERVED, prefix=PREFIX):
    report = check(rows)
    spans = report["observed"]
    if prefix != PREFIX or sum(r["bytes"] for r in spans.values()) != 126976 * 1024:
        raise ValueError("memsize order or reusable total mismatch")
    if spans["cma-2"]["bytes"] != prefix[2][1] * 1024:
        raise ValueError("default CMA size mismatch")
    start = int(spans["cma-2"]["end_exclusive"], 16)
    end = int(spans["crypto"]["base"], 16)
    size = analyze()["dynamic_requests"]["btabox_rmem"]["requested_bytes"]
    if end - start != size or size != prefix[1][1] * 1024:
        raise ValueError("no exact gap match")
    report["inferred_for_this_boot"] = {
        "cma-2": "default_CMA", "btabox_rmem": [hex(start), hex(end)],
        "end_exclusive": True, "direct_address_observed": False,
        "assumptions": "same kernel sort order, matching CMA pools, disjoint regions"}
    return report


class Tests(unittest.TestCase):
    def test_correlation(self):
        r = correlate()
        self.assertEqual(r["inferred_for_this_boot"]["btabox_rmem"],
                         ["0x8fdc00000", "0x8fe000000"])
        self.assertIsNone(r["btabox_rmem_base"])
        with self.assertRaises(ValueError):
            correlate(prefix=PREFIX[::-1])
        with self.assertRaises(ValueError):
            correlate({**OBSERVED, "cma-2": (9422847, 5120)})

    def test_live(self):
        report = check(OBSERVED)
        regions = report["observed"]
        self.assertEqual(regions["video_stream"]["end_exclusive"], "0xf5400000")
        self.assertEqual(regions["crypto"]["base"], "0x8fe000000")
        self.assertEqual(sum(v["bytes"] for v in regions.values()
                             if v["named_request"]), 104 << 20)
        self.assertFalse(regions["cma-2"]["named_request"])
        self.assertIsNone(report["btabox_rmem_base"])
        self.assertFalse(report["boot_ready"])

    def test_reject(self):
        for name, row in [("crypto", (9428992, 8191)), ("cma-2", (9428992, 1)),
                          ("video_stream", (986112 + 1024, 18432)),
                          ("crypto", (9428991, 8192))]:
            with self.assertRaises(ValueError):
                check({**OBSERVED, name: row})


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        unittest.main(argv=[sys.argv[0]])
    print(json.dumps(correlate(), indent=2))
