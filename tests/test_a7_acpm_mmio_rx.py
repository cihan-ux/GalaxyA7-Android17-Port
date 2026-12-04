"""Compile actual isolated RX source against host-only kernel service stubs."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / "port/linux-6.15/drivers/firmware/samsung"

class AcpmMmioRxTests(unittest.TestCase):
    def test_actual_rx(self):
        with tempfile.TemporaryDirectory() as t:
            tmp = Path(t)
            (tmp / "linux").mkdir()
            for name in ("delay", "io", "ktime", "math64", "slab", "string", "types", "mutex"):
                (tmp / "linux" / (name + ".h")).write_text("/* host stub */\n")
            (tmp / "linux/errno.h").write_text("#include_next <linux/errno.h>\n")
            exe = tmp / "rx"
            build = subprocess.run([
                "cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-I" + str(tmp), "-I" + str(BASE), "-I" + str(BASE.parent.parent / "regulator"),
                str(ROOT / "tests/native/test_a7_acpm_mmio_rx.c"),
                *[str(BASE / (name + ".c")) for name in (
                    "exynos7885-acpm-sram-abi-lab", "exynos7885-acpm-descriptor-snapshot-lab",
                    "exynos7885-acpm-read-plan-lab", "s2mpu08-a7-acpm-frame-lab")],
                "-o", str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("eight actual RX polling paths", result.stdout)
            self.assertIn("seven physical ACK paths", result.stdout)
            self.assertIn("70 full MMIO session transactions", result.stdout)
            self.assertIn("MMIO-backed rail query", result.stdout)
