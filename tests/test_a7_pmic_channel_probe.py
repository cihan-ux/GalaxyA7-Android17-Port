"""Run the actual PMIC channel probe C with fake kernel services, off-device."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT / 'port/linux-6.15/drivers/firmware/samsung'


class PmicChannelProbeTests(unittest.TestCase):
    def test_actual_probe_acquisition_and_failure_paths(self):
        source = (BASE / 'exynos7885-acpm-sram-probe.c').read_text()
        with tempfile.TemporaryDirectory() as temporary:
            tmp = Path(temporary)
            # Replace kernel includes only. The tested driver and descriptor
            # decoder are the production source files, with no textual edits.
            for name in re.findall(r'#include <(linux/[^>]+)>', source):
                header = tmp / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text('#include_next <linux/errno.h>\n' if name == 'linux/errno.h'
                                  else '/* Host kernel API stubs are in the harness. */\n')
            binary = tmp / 'probe-test'
            build = subprocess.run([
                'cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                '-Wno-unused-parameter', '-I' + str(tmp), '-I' + str(BASE),
                str(ROOT / 'tests/native/test_a7_pmic_channel_probe.c'),
                str(BASE / 'exynos7885-acpm-descriptor-snapshot-lab.c'),
                str(BASE / 'exynos7885-acpm-sram-abi-lab.c'),
                str(BASE / 'exynos7885-acpm-read-plan-lab.c'),
                str(BASE / 's2mpu08-a7-acpm-frame-lab.c'),
                '-o', str(binary),
            ], capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)
            run = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('16 acquisition/error/cleanup cases', run.stdout)


if __name__ == '__main__':
    unittest.main()
