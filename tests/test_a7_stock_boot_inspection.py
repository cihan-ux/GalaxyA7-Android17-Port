"""Offline boot/DTBH geometry tests; no phone or factory binary needed."""
import struct
import unittest
from tools.inspect_a7_stock_boot import split_boot, header_reservations, PAGE

def sample():
    boot = bytearray(5 * PAGE + 544)
    boot[:8] = b"ANDROID!"
    struct.pack_into("<9I", boot, 8, 64, 0, 64, 0, 0, 0, 0, PAGE, 2 * PAGE)
    off = 3 * PAGE
    struct.pack_into("<4sII", boot, off, b"DTBH", 2, 1)
    struct.pack_into("<8I", boot, off + 12, 7885, 20646, 0x217584da, 0, 0, PAGE, PAGE, 0)
    fdt = off + PAGE
    struct.pack_into(">10I", boot, fdt, 0xd00dfeed, 80, 72, 76, 40, 17, 16, 0, 4, 4)
    struct.pack_into(">QQ", boot, fdt + 40, 0xe0000000, 0xd00000)
    return boot

class StockBootInspectionTests(unittest.TestCase):
    def test_extract_with_trailing_signature(self):
        off, size, entries = split_boot(sample())
        self.assertEqual((off, size), (3 * PAGE, 2 * PAGE))
        self.assertEqual(entries[0][0]["revision_start"], 0)
        self.assertEqual(header_reservations(entries[0][1]),
                         [{"start": "0xe0000000", "size_bytes": 0xd00000}])
    def test_bad_geometry(self):
        for position, value in ((40, PAGE), (36, 4096), (3 * PAGE + 12 + 20, 0)):
            data = sample()
            struct.pack_into("<I", data, position, value)
            with self.assertRaises(ValueError):
                split_boot(data)
    def test_unterminated_reservations(self):
        data = bytearray(split_boot(sample())[2][0][1])
        struct.pack_into(">QQ", data, 56, 0xf0000000, 4096)
        with self.assertRaises(ValueError):
            header_reservations(data)
