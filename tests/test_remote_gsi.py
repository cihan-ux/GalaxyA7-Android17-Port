"""Structural corruption and sparse-size regressions for bounded GSI inspection."""
import lzma
import struct
import unittest
from unittest.mock import patch, MagicMock

from tools.inspect_remote_gsi import fetch_range, index_size, summarize


class RemoteGsiTests(unittest.TestCase):
    def parts(self, raw):
        archive = lzma.compress(bytes(raw))
        footer = archive[-12:]
        index = archive[-12-index_size(footer):-12]
        return archive, footer, index

    def erofs(self):
        raw = bytearray(4096)
        raw[1024:1028] = bytes.fromhex('e2e1f5e0')
        return self.parts(raw)

    def test_erofs_detection_keeps_authentication_and_boot_unverified(self):
        archive, footer, index = self.erofs()
        report = summarize(archive, footer, index, len(archive))
        self.assertEqual(report['filesystem'], 'erofs')
        self.assertEqual(report['xz_uncompressed_bytes'], 4096)
        self.assertFalse(report['full_sha256_verified'])
        self.assertFalse(report['android_version_verified'])
        self.assertFalse(report['phone_boot_tested'])

    def test_index_crc_corruption_is_rejected(self):
        archive, footer, index = self.erofs()
        changed = bytearray(index)
        changed[1] ^= 1
        with self.assertRaisesRegex(ValueError, 'index or CRC'):
            summarize(archive, footer, changed, len(archive))

    def test_footer_crc_corruption_is_rejected(self):
        archive, footer, index = self.erofs()
        with self.assertRaisesRegex(ValueError, 'footer or CRC'):
            summarize(archive, bytes([footer[0] ^ 1]) + footer[1:], index, len(archive))

    def test_extra_stream_or_padding_is_not_treated_as_single_image(self):
        archive, footer, index = self.erofs()
        with self.assertRaisesRegex(ValueError, 'length mismatch'):
            summarize(archive, footer, index, len(archive) + 4)

    def test_sparse_expanded_size_is_separate_from_uncompressed_archive_size(self):
        raw = bytearray(4096)
        raw[:28] = struct.pack('<IHHHHIIII', 0xed26ff3a, 1, 0, 28, 12,
                               4096, 1_000_000, 1, 0)
        archive, footer, index = self.parts(raw)
        report = summarize(archive, footer, index, len(archive))
        self.assertEqual(report['xz_uncompressed_bytes'], 4096)
        self.assertEqual(report['sparse_expanded_bytes'], 4_096_000_000)
        self.assertIn('inner filesystem not inspected', report['filesystem'])

    def test_server_ignoring_range_is_rejected_before_read(self):
        response = MagicMock()
        response.__enter__.return_value = response
        response.status = 200
        with patch('urllib.request.urlopen', return_value=response):
            with self.assertRaisesRegex(ValueError, 'refusing full download'):
                fetch_range('https://example.com/image.xz', 0, 4095, 8192)
        response.read.assert_not_called()


if __name__ == '__main__':
    unittest.main()
