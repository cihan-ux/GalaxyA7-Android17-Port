"""Inspect only the A7 flattened device tree header and reservation map.
Run locally: python3 tools/a7_fdt_reservations.py < private.dtb
Never upload the DTB. No properties, identifiers or raw addresses are emitted.
"""
import json
import struct
import sys
import unittest
from io import BytesIO


def inspect(stream):
    header = stream.read(40)
    if len(header) != 40:
        raise ValueError("short header")
    magic, total, tree, strings, offset, version, compat, _, ns, nt = struct.unpack(">10I", header)
    if magic != 0xd00dfeed or version != 17 or compat > 17:
        raise ValueError("expected FDT v17")
    if not (40 <= offset < tree < strings <= total <= 16 * 1024**2
            and offset % 8 == tree % 4 == nt % 4 == 0 and nt >= 4
            and tree + nt <= strings and strings + ns <= total):
        raise ValueError("invalid or unsupported block layout")
    if len(stream.read(offset - 40)) != offset - 40:
        raise ValueError("short header padding")
    count = hits = 0
    while offset + 16 <= tree and count <= 4096:
        pair = stream.read(16)
        if len(pair) != 16:
            break
        start, size = struct.unpack(">QQ", pair)
        if start == size == 0:
            return dict(header_entries=count, legacy_ramoops_intersections=hits,
                        dynamic_allocations_checked=False, boot_ready=False)
        if not size or start + size > 2**64:
            raise ValueError("invalid reservation")
        # SM-A750F parameters measured 2026-12-17, end is exclusive.
        hits += int(start < 0x92408000 and start + size > 0x92400000)
        offset += 16
        count += 1
    raise ValueError("missing terminator or oversized map")


class Tests(unittest.TestCase):
    def sample(self, *entries):
        data = b"".join(struct.pack(">QQ", *e) for e in entries)
        tree = 40 + len(data)
        return struct.pack(">10I", 0xd00dfeed, tree+16, tree, tree+16,
                           40, 17, 16, 0, 0, 16) + data

    def test_live_header_layout(self):
        # SM-A750F header, 2026-12-17. Reservation data below is synthetic.
        header = bytes.fromhex(
            "d00dfeed 00027ec7 00000048 00022a84 00000028 "
            "00000011 00000010 00000000 00005443 00022a3c")
        self.assertEqual(struct.unpack_from(">I", header, 4)[0], 163527)
        with self.assertRaises(ValueError):
            inspect(BytesIO(header))
        for start in (0, 0x92400000):
            stream = BytesIO(header + struct.pack(">QQQQ", start, 32, 0, 0))
            self.assertEqual(inspect(stream)["header_entries"], 1)
            self.assertEqual(stream.tell(), 72)

    def test_ranges(self):
        blob = self.sample((0x923fffff, 1), (0x92400000, 32768),
                           (0x92408000, 1), (0x892400000, 64), (0, 0))
        result = inspect(BytesIO(blob))
        self.assertEqual(result["header_entries"], 4)
        self.assertEqual(result["legacy_ramoops_intersections"], 1)
        self.assertFalse(result["boot_ready"])
        self.assertEqual(inspect(BytesIO(self.sample((0, 0))))["header_entries"], 0)

    def test_bad_maps(self):
        for blob in (b"", self.sample((1, 1)), self.sample((1, 0), (0, 0)),
                     self.sample((2**64-1, 2), (0, 0)), self.sample((0, 0))[:-1]):
            with self.assertRaises(ValueError):
                inspect(BytesIO(blob))


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        unittest.main(argv=[sys.argv[0]])
    try:
        print(json.dumps(inspect(sys.stdin.buffer)))
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
