"""Mutation checks for ACPM read-only descriptor snapshot source."""
import sys
import subprocess
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_a7_acpm_descriptor_snapshot import SRC, HDR, audit


class DescriptorSnapshotSafetyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = SRC.read_text()
        cls.header = HDR.read_text()

    def test_native_single_rx_observation(self):
        root = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "descriptor"
            build = subprocess.run([
                "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I" + str(SRC.parent), str(SRC),
                str(SRC.parent / "exynos7885-acpm-sram-abi-lab.c"),
                str(root / "tests/native/test_a7_acpm_descriptor_snapshot.c"),
                "-o", str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("bounded single RX observation", run.stdout)

    def test_reject_missing_rx_observation_guards(self):
        for guard, wrong in (
            ("!a7_same_geometry(expected, before)", "a7_same_geometry(expected, before)"),
            ("!a7_equal_bytes(before, &after, sizeof(after))", "0"),
            ("if (idle_only ||", "if (0 ||"),
        ):
            self.assertTrue(audit(self.source.replace(guard, wrong), self.header))

    def test_source_keeps_inert_guards(self):
        self.assertEqual(audit(self.source, self.header), [])

    def test_reject_accidental_io(self):
        self.assertTrue(audit(self.source + "\nwritel(1, regs);", self.header))
        self.assertTrue(audit(self.source + "\nvolatile unsigned int *p;", self.header))

    def test_reject_missing_double_view_check(self):
        self.assertTrue(audit(self.source.replace("first == second", "first != second"), self.header))

    def test_reject_unsafe_descriptor_length(self):
        self.assertTrue(audit(self.source.replace("result.layout.mlen != 16U", "result.layout.mlen != 1024U"), self.header))

    def test_reject_unchecked_queue_index(self):
        self.assertTrue(audit(self.source.replace("first != second || first >= qlen", "first > qlen"), self.header))

    def test_reject_missing_region_nonoverlap_check(self):
        altered = self.source.replace("a7_regions_disjoint(regions,",
                                      "allow_overlapping_regions(regions,")
        self.assertNotEqual(altered, self.source)
        self.assertTrue(audit(altered, self.header))

    def test_reject_bypassing_prefix_bounds(self):
        self.assertTrue(audit(self.source.replace("a7_acpm_validate_fw_prefix(", "unsafe_prefix("), self.header))


if __name__ == "__main__":
    unittest.main()
