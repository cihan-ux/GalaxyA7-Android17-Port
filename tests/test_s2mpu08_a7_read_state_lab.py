"""Compile the real read-state decoder and audit the unregistered kernel adapter."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "port/linux-6.15/drivers/regulator"

class S2mpu08ReadStateTests(unittest.TestCase):
    def test_native_read_state(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-pedantic", "-I" + str(SRC),
                            str(ROOT / "tests/native/test_s2mpu08_a7_read_state_lab.c"),
                            "-o", str(exe)], check=True)
            result = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("128 rev0 LDO35 states", result.stdout)

    def test_adapter_has_no_write_or_registration(self):
        source = "\n".join((SRC / name).read_text() for name in
                           ("s2mpu08-a7-read-state-lab.c", "s2mpu08-a7-read-state-lab.h"))
        code = re.sub(r"/\*.*?\*/|//[^\n]*", "", source, flags=re.S)
        self.assertNotRegex(code, r"\b(?:regmap_write|regmap_update_bits|writel|writeb|mbox_send_message|regulator_register|devm_regulator_register|module_init|module_platform_driver)\b")
        self.assertNotRegex(code, r"\.(?:enable|disable|set_voltage_sel)\s*=")
        self.assertIn(".get_voltage_sel = a7_get_voltage_sel", code)
        self.assertIn(".is_enabled = a7_is_enabled", code)
        self.assertIn("mutex_lock(&ctx->lock)", code)
        self.assertIn("mutex_unlock(&ctx->lock)", code)
