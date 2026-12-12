"""Prevent an enabled legacy syscall from being mistaken for GSI compatibility."""
import unittest
from unittest.mock import patch

from tools.check_gsi_bpf_gate import config_setting, report, verify_first_gate


class GsiBpfGateTests(unittest.TestCase):
    def test_unknown_binary_is_not_given_reviewed_thresholds(self):
        with self.assertRaisesRegex(ValueError, 'Unreviewed netbpfload'):
            verify_first_gate(b'Android S & T require kernel 4.9.\0')

    def test_conflicting_evaluated_config_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'ambiguous'):
            config_setting('CONFIG_BPF_SYSCALL=y\n# CONFIG_BPF_SYSCALL is not set\n',
                           'CONFIG_BPF_SYSCALL')

    def test_missing_syscall_config_is_unknown(self):
        with self.assertRaisesRegex(ValueError, 'Missing'):
            config_setting('CONFIG_BPF=y\n', 'CONFIG_BPF_SYSCALL')

    def test_enabling_syscall_on_44_does_not_fix_version_gate(self):
        with patch('tools.check_gsi_bpf_gate.verify_first_gate',
                   return_value={'minimum_major_minor': [4, 9]}):
            result = report(b'unused', 'VERSION = 4\nPATCHLEVEL = 4\nSUBLEVEL = 302\n',
                            'CONFIG_BPF_SYSCALL=y\n')
        self.assertTrue(result['blocked'])
        self.assertFalse(result['first_kernel_gate_pass'])

    def test_first_version_gate_pass_is_not_android17_compatibility(self):
        with patch('tools.check_gsi_bpf_gate.verify_first_gate',
                   return_value={'minimum_major_minor': [4, 9]}):
            result = report(b'unused', 'VERSION = 4\nPATCHLEVEL = 9\nSUBLEVEL = 0\n',
                            'CONFIG_BPF_SYSCALL=y\n')
        self.assertFalse(result['blocked'])
        self.assertFalse(result['full_android17_bpf_compatibility_verified'])
        self.assertFalse(result['phone_boot_tested'])


if __name__ == '__main__':
    unittest.main()
