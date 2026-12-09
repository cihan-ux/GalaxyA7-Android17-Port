"""Stock-layout ambiguity, privacy and image-boundary regression tests."""
import gzip
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from tools.collect_a7_gsi import collect, config_summary, layout_assessment, mount_summary, vintf_summary, physical_system_bytes
from tools.prepare_a7_gsi import assess, ext_dimensions
from tools.stage_a7_gsi_source import verify_base


class StockGsiDiagnosticsTests(unittest.TestCase):
    def test_physical_partition_size_deduplicates_same_alias(self):
        self.assertEqual(physical_system_bytes('mmcblk0p23 23 7864320\n' * 2), 4026531840)
        self.assertEqual(physical_system_bytes('sda12 12 100\n'), 51200)

    def test_physical_partition_size_fails_closed(self):
        for invalid in ('', 'dm-0 1 100', 'mmcblk0 1 100', 'mmcblk0p2 3 100',
                        'mmcblk0p2 2 0', 'mmcblk0p2 2 100\nmmcblk0p3 3 100',
                        'mmcblk0p2 2 100\nmmcblk0p2 2 101', 'PRIVATE'):
            with self.subTest(invalid=invalid):
                self.assertIsNone(physical_system_bytes(invalid))

    def test_mount_report_discards_userdata_and_block_identifiers(self):
        text = ('1 0 0:1 / /system ro - ext4 /dev/block/mmcblk0p1 ro\n'
                '2 0 0:2 / /data/private ro - ext4 /dev/disk/PRIVATE-ID ro\n')
        result = mount_summary(text)
        self.assertEqual(result, [{'mountpoint': '/system', 'filesystem': 'ext4', 'source_kind': 'mmc'}])
        self.assertNotIn('PRIVATE', json.dumps(result))

    def test_a_only_does_not_select_image_variant(self):
        props = {'ro.product.cpu.abilist': 'arm64-v8a,armeabi-v7a',
                 'ro.build.ab_update': '', 'ro.build.system_root_image': 'false'}
        result = layout_assessment(props, {'CONFIG_ARM64': 'y',
                                  'CONFIG_ANDROID_BINDER_IPC_32BIT': 'n'}, True)
        self.assertEqual(result['binder_bits'], '64')
        self.assertEqual(result['gsi_variant'], 'unresolved')
        self.assertFalse(result['flash_ready'])

    def test_missing_binder_flag_stays_unknown(self):
        result = layout_assessment({}, {'CONFIG_ARM64': 'y'}, None)
        self.assertEqual(result['binder_bits'], 'unknown')

    def test_only_kernel_capability_allowlist_is_exported(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'config.gz'
            path.write_bytes(gzip.compress(b'CONFIG_ARM64=y\nCONFIG_SECRET_SERIAL=private\n'
                                           b'# CONFIG_BPF_SYSCALL is not set\n'))
            result = config_summary(path)
        self.assertEqual(result['CONFIG_ARM64'], 'y')
        self.assertEqual(result['CONFIG_BPF_SYSCALL'], 'n')
        self.assertNotIn('private', json.dumps(result))

    def test_adb_errors_do_not_leak_stderr_or_identifiers(self):
        calls = []
        def fake_run(command, **kwargs):
            calls.append(command)
            return subprocess.CompletedProcess(command, 1, '', 'SERIAL_PRIVATE user@computer')
        with patch('tools.collect_a7_gsi.subprocess.run', side_effect=fake_run):
            result = collect('adb', {})
        self.assertNotIn('SERIAL_PRIVATE', json.dumps(result))
        self.assertTrue(result['collection_errors'])
        for command in calls:
            self.assertEqual(command[:3], ['adb', '-d', 'shell'])
            self.assertNotIn('setprop', command)
            if command[3] == 'getprop':
                self.assertEqual(len(command), 5)  # no unfiltered getprop

    def test_manifest_fqname_versions(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'manifest.xml'
            path.write_text('<manifest><hal><name>android.hardware.radio</name>'
                            '<fqname>@1.4::IRadio/slot1</fqname>'
                            '<fqname>@1.4::IRadio/slot2</fqname>'
                            '<fqname>@1.5::IRadio</fqname></hal>'
                            '<hal format="aidl"><name>example</name>'
                            '<fqname>IRadio/slot1</fqname></hal></manifest>')
            hals = vintf_summary([path])[0]['hals']
        self.assertEqual(hals, [{'name': 'android.hardware.radio', 'versions': ['1.4']},
                                {'name': 'example', 'versions': []}])

    def test_vintf_summary_excludes_instances_and_private_paths(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'private-name.xml'
            path.write_text('<manifest target-level="3"><hal><name>android.hardware.camera.provider</name>'
                            '<version>2.4</version><interface><name>ICameraProvider</name>'
                            '<instance>PRIVATE_INSTANCE</instance></interface></hal></manifest>')
            summary = vintf_summary([path])
        encoded = json.dumps(summary)
        self.assertNotIn('PRIVATE_INSTANCE', encoded)
        self.assertNotIn('private-name', encoded)
        self.assertEqual(summary[0]['target_level'], '3')


class GsiPreparationTests(unittest.TestCase):
    def test_raw_ext_dimension_exceeding_image_is_rejected(self):
        sb = bytearray(1024); sb[56:58] = b'\x53\xef'
        struct.pack_into('<I', sb, 4, 2048)
        with self.assertRaisesRegex(ValueError, 'beyond image'):
            ext_dimensions(sb, 4096)

    def test_64bit_filesystem_size_is_not_truncated(self):
        sb = bytearray(1024); sb[56:58] = b'\x53\xef'
        struct.pack_into('<I', sb, 4, 1)
        struct.pack_into('<I', sb, 96, 0x80)
        struct.pack_into('<I', sb, 336, 1)
        with self.assertRaisesRegex(ValueError, 'beyond image'):
            ext_dimensions(sb, 2**32)

    def test_vndk29_and_stock_kernel_are_independent_blockers(self):
        result = assess({'stock_kernel_release': '4.4.177-22371317',
                         'vendor_vndk': 29, 'image_bytes': 2_400_296_960}, [31, 32, 33, 34])
        self.assertTrue(any('>=5.10' in s for s in result['blockers']))
        self.assertTrue(any('VNDK 29' in s for s in result['blockers']))
        self.assertFalse(result['image_exported'])

    def test_bpf_disabled_even_on_new_kernel_remains_blocked(self):
        report = assess({'stock_kernel_release': '6.15.0', 'vendor_vndk': 29,
                         'image_bytes': 100}, [29], {'kernel_config': {
                             'CONFIG_BPF': 'y', 'CONFIG_BPF_SYSCALL': 'n', 'CONFIG_BPF_JIT': 'n'}})
        self.assertTrue(any('CONFIG_BPF_SYSCALL disabled' in s for s in report['blockers']))
        self.assertTrue(any('CONFIG_BPF_JIT disabled' in s for s in report['blockers']))
        self.assertFalse(report['flash_ready'])

    def test_factory_pit_fit_does_not_replace_live_capacity(self):
        p = {'stock_kernel_release': '4.4.177', 'vendor_vndk': 29,
             'image_bytes': 2400296960, 'factory_system_reference': {
                 'capacity_bytes': 4093640704, 'device_type': 'MMC',
                 'block_bytes': 512, 'block_count': 7995392}}
        result = assess(p, [29])
        self.assertTrue(result['fits_factory_reference_before_reserved_space'])
        self.assertEqual(result['factory_reference_remaining_bytes'], 1693343744)
        self.assertTrue(any('Exact physical system partition size unknown' in s for s in result['blockers']))
        self.assertFalse(result['flash_ready'])
        p['factory_system_reference']['capacity_bytes'] += 1
        self.assertIsNone(assess(p, [29])['fits_factory_reference_before_reserved_space'])

    def test_old_manifest_level_missing_from_system_inventory(self):
        p = {'stock_kernel_release': '4.4.177', 'vendor_vndk': 29, 'image_bytes': 100,
             'stock_manifest_target_levels_observed': [1],
             'candidate_system_fcm_levels_observed': [7, 8, 202404, 202504, 202604]}
        result = assess(p, [29])
        self.assertEqual(result['manifest_levels_absent_from_candidate_system'], [1])
        self.assertTrue(any('merged checkvintf required' in s for s in result['blockers']))
        self.assertFalse(result['flash_ready'])
        result = assess(p, [29], {'vintf': [{'root': 'manifest', 'target_level': '7'}]})
        self.assertEqual(result['manifest_levels_absent_from_candidate_system'], [])
        self.assertFalse(result['flash_ready'])

    def test_new_kernel_and_vndk_alone_do_not_prove_hardware(self):
        result = assess({'stock_kernel_release': '6.15.0', 'vendor_vndk': 29,
                         'image_bytes': 100}, [29], {'physical_system_partition_bytes': 200})
        self.assertFalse(result['flash_ready'])

    def test_source_changes_require_exact_upstream_blob(self):
        with self.assertRaisesRegex(ValueError, 'differs from reviewed'):
            verify_base(b'SELINUX_IGNORE_NEVERALLOWS := true\n')


if __name__ == '__main__':
    unittest.main()
