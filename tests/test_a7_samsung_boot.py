import hashlib
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] /
                       "port/lineage-24.0/device/samsung/a7y18lte"))
import pack_samsung_boot as boot


class A7SamsungBootTests(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(3 * boot.PAGE_SIZE)
        struct.pack_into("<8s9I", self.image, 0, b"ANDROID!",
                         64, 0x10008000, 3, 0x11000000, 0, 0,
                         0x10000100, boot.PAGE_SIZE, 0)
        self.image[boot.PAGE_SIZE + 56:boot.PAGE_SIZE + 60] = b"ARM\x64"
        self.image[2 * boot.PAGE_SIZE:2 * boot.PAGE_SIZE + 3] = b"ram"
        self.dtbh = bytearray(2 * boot.PAGE_SIZE)
        struct.pack_into("<4sII8I", self.dtbh, 0, b"DTBH", 2, 1,
                         *boot.DTBH_A7_REFERENCE_SELECTOR, 0, 0,
                         boot.PAGE_SIZE, boot.PAGE_SIZE, 32)
        struct.pack_into(">II", self.dtbh, boot.PAGE_SIZE, 0xD00DFEED, 40)

    def test_legacy_id_covers_all_four_lengths_and_payloads(self):
        image = boot.pack_boot(self.image, self.dtbh)
        kernel = self.image[boot.PAGE_SIZE:boot.PAGE_SIZE + 64]
        expected_id = hashlib.sha1(
            kernel + struct.pack("<I", 64) + b"ram" + struct.pack("<2I", 3, 0)
            + self.dtbh + struct.pack("<I", len(self.dtbh))
        ).digest()
        self.assertEqual(image[576:608], expected_id.ljust(32, b"\0"))
        self.assertEqual(struct.unpack_from("<I", image, 40)[0], len(self.dtbh))
        self.assertTrue(image.endswith(self.dtbh + boot.SAMSUNG_TRAILER))

    def test_rejects_oversize_output_including_samsung_marker(self):
        total = len(self.image) + len(self.dtbh) + len(boot.SAMSUNG_TRAILER)
        with self.assertRaisesRegex(ValueError, "limit"):
            boot.pack_boot(self.image, self.dtbh, partition_size=total - 1)
        self.assertEqual(len(boot.pack_boot(self.image, self.dtbh, total)), total)

    def test_rejects_already_packaged_or_non_v0_input(self):
        struct.pack_into("<I", self.image, 40, 2)
        with self.assertRaisesRegex(ValueError, "boot v0"):
            boot.pack_boot(self.image, self.dtbh)

    def test_rejects_dtb_outside_its_dtbh_section(self):
        struct.pack_into(">I", self.dtbh, boot.PAGE_SIZE + 4, boot.PAGE_SIZE + 1)
        with self.assertRaisesRegex(ValueError, "complete FDT"):
            boot.pack_boot(self.image, self.dtbh)


    def make_revision_dtbh(self, revisions, duplicate=False):
        data = bytearray((1 + len(revisions)) * boot.PAGE_SIZE)
        boot.DTBH_HEADER.pack_into(data, 0, b"DTBH", 2, len(revisions))
        for i, (first, last) in enumerate(revisions):
            offset = (i + 1) * boot.PAGE_SIZE
            boot.DTBH_ENTRY.pack_into(data, boot.DTBH_HEADER.size + i * boot.DTBH_ENTRY.size,
                                     *boot.DTBH_A7_REFERENCE_SELECTOR, first, last,
                                     offset, boot.PAGE_SIZE, 32)
            struct.pack_into(">III", data, offset, 0xD00DFEED, 40, 0 if duplicate else i)
        return data

    def test_complete_reference_revision_coverage(self):
        dtbh = self.make_revision_dtbh(((3, 255), (0, 0), (1, 2)))
        packed = boot.pack_boot(self.image, dtbh, require_all_revisions=True)
        self.assertTrue(packed.endswith(dtbh + boot.SAMSUNG_TRAILER))

    def test_missing_or_overlapping_revision_ranges_rejected(self):
        for revisions in (((0, 0),), ((0, 0), (1, 3), (3, 255)),
                          ((0, 0), (1, 2), (4, 255)),
                          ((0, 0), (1, 2), (3, 255), (3, 255))):
            with self.subTest(revisions=revisions):
                dtbh = self.make_revision_dtbh(revisions)
                with self.assertRaisesRegex(ValueError, "exactly revision ranges"):
                    boot.pack_boot(self.image, dtbh, require_all_revisions=True)

    def test_duplicate_lab_payloads_rejected_even_with_correct_ranges(self):
        dtbh = self.make_revision_dtbh(boot.DTBH_A7_REVISION_RANGES, duplicate=True)
        with self.assertRaisesRegex(ValueError, "three distinct FDT"):
            boot.pack_boot(self.image, dtbh, require_all_revisions=True)
