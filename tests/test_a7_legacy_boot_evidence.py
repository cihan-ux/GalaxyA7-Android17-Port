"""Archived source inference is not a live ramoops reservation."""
import unittest
from tools.check_a7_legacy_boot_evidence import analyze


class LegacyBootEvidenceTests(unittest.TestCase):
    def test_dynamic_and_snapshot(self):
        report = analyze()
        self.assertEqual(report["dynamic_total_bytes"], 108 * 1024**2)
        stream = report["dynamic_requests"]["video_stream"]
        self.assertEqual(stream["requested_bytes"], 72*1024**2)
        self.assertEqual(stream["alignment_bytes"], 4*1024**2)
        self.assertEqual(stream["legacy_alignment_cells"], 2)
        self.assertIsNone(stream["actual_allocation_address"])
        self.assertEqual(report["legacy_snapshot"]["bootarg_base"], "0x91200000")
        self.assertEqual(report["legacy_snapshot"]["source_derived_bytes"], 18*1024**2+32768)
        pstore = report["source_derived_ramoops"]
        self.assertEqual(pstore["address"], "0x92400000")
        self.assertEqual(pstore["bytes"], 32768)
        self.assertEqual(pstore["console_size"], 0)
        self.assertFalse(pstore["live_verified"])
        self.assertEqual(report["legacy_timer_declared_hz"], 26000000)
        self.assertFalse(report["boot_ready"])
