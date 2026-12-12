"""Offline header and geometry tests using synthetic files, never flash media."""
import gzip
import json
import struct
import unittest
from pathlib import Path
from tools.check_a7_boot_contract import arm64_image, dtb_header, factory_geometry, candidate_report, stock_header_report
from test_a7_stock_boot_inspection import sample


def image():
    data = bytearray(4096)
    struct.pack_into("<6Q", data, 8, 0, 8192, 0xa, 0, 0, 0)
    data[56:60] = b"ARM\x64"
    return data


def dtb():
    data = bytearray(64)
    struct.pack_into(">10I", data, 0, 0xd00dfeed, 64, 56, 60, 40, 17, 16, 0, 4, 4)
    return data


class BootContractTests(unittest.TestCase):
    def setUp(self):
        self.factory = json.loads((Path(__file__).resolve().parents[1] / "config/a7-stock-boot-memory-reference.json").read_text())

    def test_factory_geometry(self):
        parsed = factory_geometry(self.factory)
        self.assertEqual(parsed["trailing_bytes"], 544)
        self.assertEqual(parsed["revision_5_factory_range"], [3, 255])
        self.assertIsNone(parsed["stock_load_addresses"])

    def test_virtual_parts_not_flashable(self):
        result = candidate_report(image(), dtb(), gzip.compress(b"synthetic"), self.factory)
        self.assertEqual(result["image"]["effective_image_bytes"], 8192)
        self.assertEqual(result["image"]["file_bytes"], 4096)
        self.assertEqual(result["image"]["page_bytes"], 4096)
        self.assertTrue(result["fits_factory_file_byte_count"])
        self.assertFalse(result["boot_ready"])

    def test_bad_image_header(self):
        for offset, number in ((16, 10), (24, 0xb), (24, 0xc), (24, 0x12), (32, 1)):
            bad = image()
            struct.pack_into("<Q", bad, offset, number)
            with self.assertRaises(ValueError):
                arm64_image(bad)
        with self.assertRaises(ValueError):
            arm64_image(b"not Linux")

    def test_bad_fdt_and_gzip(self):
        bad = dtb()
        struct.pack_into(">I", bad, 4, 500)
        with self.assertRaises(ValueError):
            dtb_header(bad)
        with self.assertRaises(ValueError):
            candidate_report(image(), dtb(), b"not gzip", self.factory)

    def test_stock_header_only_no_private_commandline(self):
        data = sample()
        struct.pack_into("<I", data, 12, 0x80080000)
        data[2048:2051] = b"\x1f\x8b\x08"
        data[64:72] = b"PRIVATE!"
        report = stock_header_report(data, self.factory)
        self.assertEqual(report["kernel_load_field"], "0x80080000")
        self.assertEqual(report["kernel_payload_encoding"], "gzip")
        self.assertFalse(report["matches_factory_reference_sha256"])
        self.assertFalse(report["boot_ready"])
        self.assertNotIn("PRIVATE", repr(report))
