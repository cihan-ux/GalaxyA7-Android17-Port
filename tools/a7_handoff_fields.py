"""Compare exactly 48 Android legacy boot header bytes with boot-contract.json.
Usage: python3 tools/a7_handoff_fields.py boot-contract.json < header.hex
Treat fields as hypotheses only. This tool never opens a block device.
"""
import json
from pathlib import Path
import struct
import sys
import unittest

from check_a7_legacy_boot_evidence import analyze, contains, overlaps
from check_a7_rev05_memory_dtb import load_reference, require


def compare(prefix, report):
    require(len(prefix) == 48 and prefix[:8] == b"ANDROID!", "expected 48 Android header bytes")
    kernel, ka, rd, ra, second, _, tags, page, dt, _ = struct.unpack_from("<10I", prefix, 8)
    require(page == 2048 and kernel and rd and not second and dt > 4,
            "not the expected legacy A7 DT layout")
    ram, fixed = load_reference()
    old = analyze()["legacy_snapshot"]
    avoid = list(fixed.values()) + [(0xe0000000, 13 << 20),
                                   (int(old["bootarg_base"], 16), old["source_derived_bytes"])]
    image = report["image"]
    offset = int(image["text_offset_hex"], 16)
    spans = {"kernel": (ka, image["effective_image_bytes"]),
             "ramdisk": (ra, report["initramfs_bytes"]),
             "tags_as_dtb": (tags, report["dtb"]["file_bytes"])}
    issues = []
    if ka < offset or (ka - offset) % (2 << 20):
        issues.append("Image text offset or alignment")
    if tags % 8 or spans["tags_as_dtb"][1] > 2 << 20:
        issues.append("DTB alignment or size")
    # Compare against this boot's named CMA observations as a separate warning.
    # These regions can move on a different kernel.
    from a7_live_cma import OBSERVED
    cma = [(pfn * 4096, count * 4096) for pfn, count in OBSERVED.values()]
    historical_cma_hits = []
    prior = []
    for name, (start, size) in spans.items():
        require(isinstance(size, int) and size > 0, "bad size")
        end = start + size
        if not contains(ram.values(), start, end):
            issues.append(name + " outside known RAM")
        if overlaps(start, end, avoid):
            issues.append(name + " intersects historical exclusions")
        if overlaps(start, end, prior):
            issues.append(name + " overlaps another candidate span")
        if overlaps(start, end, cma):
            historical_cma_hits.append(name)
        prior.append((start, size))
    return {"hypothesis_only": True, "boot_ready": False, "issues": issues,
            "previous_boot_cma_intersections": historical_cma_hits,
            "fields": {key: hex(val[0]) for key, val in spans.items()},
            "unverified": ["decompression and relocation", "tags meaning",
                           "loader fixups and temporary allocations", "runtime device state"]}


class Tests(unittest.TestCase):
    def test_measured_image(self):
        # Synthetic header fields only. No kernel placement is proposed.
        cfg = Path(__file__).resolve().parents[1] / "config/a7-ram-contract-50038586797.json"
        contract = json.loads(cfg.read_text())
        image = contract["image"]
        self.assertEqual(image["effective_image_bytes"] - image["file_bytes"], 386560)
        def probe(delta, tags=0x8a000000):
            data = b"ANDROID!" + struct.pack("<10I", image["file_bytes"], 0x82000000,
                contract["initramfs_bytes"], 0x82000000 + delta, 0, 0, tags, 2048, 8192, 0)
            return compare(data, contract)
        extent = image["effective_image_bytes"]
        for delta in (image["file_bytes"], extent - 1):
            self.assertIn("ramdisk overlaps another candidate span", probe(delta)["issues"])
        self.assertEqual(probe(extent)["issues"], [])
        self.assertFalse(probe(extent)["boot_ready"])
        self.assertIn("tags_as_dtb intersects historical exclusions",
                      probe(extent, 0xe0000000)["issues"])
        self.assertEqual(probe(extent, 0xf0c00000)["previous_boot_cma_intersections"],
                         ["tags_as_dtb"])
        self.assertEqual(probe(extent, 0xf0bfa000)["previous_boot_cma_intersections"], [])

    def test_fields(self):
        report = {"image": {"effective_image_bytes": 8 << 20, "text_offset_hex": "0x0"},
                  "initramfs_bytes": 65536, "dtb": {"file_bytes": 8192}}
        def prefix(k=0x82000000, r=0x89000000, t=0x8a000000):
            return b"ANDROID!" + struct.pack("<10I", 123, k, 456, r, 0, 0, t, 2048, 8192, 0)
        self.assertEqual(compare(prefix(), report)["issues"], [])
        self.assertFalse(compare(prefix(), report)["boot_ready"])
        for bad in (prefix(k=0x82080000), prefix(t=0xe0000000), prefix(r=0x82600000),
                    prefix(t=0x8a000001), prefix(k=0)):
            self.assertTrue(compare(bad, report)["issues"])
        with self.assertRaises(ValueError):
            compare(prefix()[:-1], report)


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        unittest.main(argv=[sys.argv[0]])
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    with Path(sys.argv[1]).open() as file:
        result = compare(bytes.fromhex(sys.stdin.read(512)), json.load(file))
    print(json.dumps(result, indent=2))
