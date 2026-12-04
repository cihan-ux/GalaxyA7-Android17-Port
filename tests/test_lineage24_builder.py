"""Regression tests for the read-only LineageOS 24 builder preflight."""
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tools.check_lineage24_builder import GIB, LUNCH_CHOICE, REQUIRED, evaluate


class Lineage24BuilderPreflightTests(unittest.TestCase):
    def make_checkout(self, root: Path, product_source: str) -> None:
        for relative in REQUIRED:
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("\n")
        (root / "device/samsung/a7y18lte/AndroidProducts.mk").write_text(
            product_source
        )

    def evaluate_checkout(self, root: Path):
        with patch("tools.check_lineage24_builder.ram_limit", return_value=64 * GIB), \
                patch("tools.check_lineage24_builder.shutil.which", return_value="/usr/bin/tool"):
            return evaluate(root, "existing", min_disk_gib=1, min_ram_gib=1)

    def test_product_declaration_is_not_reported_as_successful_lunch(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            self.make_checkout(
                root,
                "PRODUCT_MAKEFILES += $(LOCAL_DIR)/lineage_a7y18lte.mk\n"
                "COMMON_LUNCH_CHOICES := \\\n"
                f"    {LUNCH_CHOICE}\n",
            )

            report = self.evaluate_checkout(root)

        self.assertTrue(report["android17_product_declaration_found"])
        self.assertTrue(report["checks"]["android17_product_declaration"])
        self.assertEqual(report["target_selection_status"], "not_run")
        self.assertFalse(report["target_selection_verified"])
        self.assertIsNone(report["target_product"])
        self.assertIn(f"lunch {LUNCH_CHOICE}", report["target_selection_command"])
        self.assertIn("get_build_var TARGET_PRODUCT", report["target_selection_command"])
        self.assertTrue(report["ready_for_next_review"])

    def test_missing_product_declaration_is_separate_from_unrun_selection(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            self.make_checkout(
                root,
                f"# {LUNCH_CHOICE} is only a comment\n",
            )

            report = self.evaluate_checkout(root)

        self.assertFalse(report["android17_product_declaration_found"])
        self.assertFalse(report["checks"]["android17_product_declaration"])
        self.assertEqual(report["target_selection_status"], "not_run")
        self.assertFalse(report["target_selection_verified"])
        self.assertFalse(report["ready_for_next_review"])


if __name__ == "__main__":
    unittest.main()
