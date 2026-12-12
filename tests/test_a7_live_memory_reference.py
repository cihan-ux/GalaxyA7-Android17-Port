"""Verify the report-to-DTB byte decoding independently of a compiler."""
import unittest
from tools.check_a7_rev05_memory_dtb import decode_reg, load_reference


class LiveMemoryReferenceTests(unittest.TestCase):
    def test_exact_cells(self):
        self.assertEqual(decode_reg("00 00 00 08 80 00 00 00 80 00 00 00"),
                         (0x880000000, 0x80000000))
        # This is 0x2000 (8 KiB), not the formerly mistranscribed 0x200000.
        self.assertEqual(decode_reg("00 00 00 00 80 00 20 00 00 00 20 00"),
                         (0x80002000, 8192))
        with self.assertRaises(ValueError):
            decode_reg("00 00 00 00")

    def test_report_totals_and_zero_placeholder(self):
        ram, fixed = load_reference()
        self.assertEqual(sum(size for _, size in ram.values()), 4053 * 1024**2)
        self.assertEqual(sum(size for _, size in fixed.values()), 212348928)
        self.assertNotIn("memory@900000000", ram)
        self.assertEqual(fixed["dram-test@80002000"], (0x80002000, 8192))
