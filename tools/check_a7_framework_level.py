#!/usr/bin/env python3
"""Check exact FCM availability in loose, read-only VINTF metadata.

Pass an extracted root with vendor, system and optionally system_ext/product.
This is an input preflight only, not libvintf, a flash test, or a boot verdict.
"""
import argparse
import json
import re
from pathlib import Path
import tempfile
import unittest
from xml.etree import ElementTree as ET

MAX_XML = 2**20
PARTITIONS = ("system", "system_ext", "product")


def parse_xml(path):
    if not path.is_file() or path.is_symlink():
        raise ValueError(f"expected a regular XML file: {path.name}")
    with path.open("rb") as f:
        data = f.read(MAX_XML + 1)
    if not data or len(data) > MAX_XML:
        raise ValueError(f"XML size outside allowed range: {path.name}")
    xml = data.decode("utf-8-sig")
    if re.search(r"<!\s*(?:DOCTYPE|ENTITY)\b", xml, re.I):
        raise ValueError(f"XML declarations not supported: {path.name}")
    return ET.fromstring(xml)


def level(s):
    if not isinstance(s, str) or not re.fullmatch(r"[1-9][0-9]{0,8}", s):
        raise ValueError("missing or invalid VINTF level")
    return int(s)


def inspect(root):
    d = parse_xml(root / "vendor/etc/vintf/manifest.xml")
    if d.tag != "manifest" or d.get("type") != "device":
        raise ValueError("expected a device-type vendor manifest")
    want = level(d.get("target-level"))
    numbered, unnumbered = [], []
    for part in PARTITIONS:
        base = root / part / "etc/vintf"
        for p in sorted(base.glob("compatibility_matrix*.xml")):
            x = parse_xml(p)
            if x.tag != "compatibility-matrix" or x.get("type") != "framework":
                raise ValueError(f"expected a framework-type matrix: {part}/{p.name}")
            if x.get("level") is None:
                unnumbered.append(f"{part}/{p.name}")
            else:
                numbered.append((level(x.get("level")), f"{part}/{p.name}"))
    if not numbered:
        raise ValueError("no numbered platform matrices supplied")
    exact = sorted(name for n, name in numbered if n == want)
    return {
        "vendor_target_fcm": want,
        "framework_numbered_levels": sorted(set(n for n, _ in numbered)),
        "framework_unnumbered_matrices": unnumbered,
        "framework_exact_level_files": exact,
        "status": "exact_level_present_only" if exact else "exact_level_absent",
        "checkvintf_executed": False,
        "hardware_boot_verified": False,
    }


class Tests(unittest.TestCase):
    def setUp(self):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.root = Path(d.name)
        self.put("vendor", "manifest.xml", '<manifest type="device" target-level="3"/>')

    def put(self, part, path, text):
        p = self.root / part / "etc/vintf" / path
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")
        return p

    def test_no_exact_level_even_with_unnumbered(self):
        self.put("system", "compatibility_matrix.7.xml", '<compatibility-matrix type="framework" level="7"/>')
        self.put("product", "compatibility_matrix.device.xml", '<compatibility-matrix type="framework"/>')
        p = inspect(self.root)
        self.assertEqual(p["status"], "exact_level_absent")
        self.assertFalse(p["checkvintf_executed"])

    def test_reads_xml_level_not_filename(self):
        self.put("system_ext", "compatibility_matrix.test.xml", '<compatibility-matrix type="framework" level="3"/>')
        p = inspect(self.root)
        self.assertEqual(p["status"], "exact_level_present_only")
        self.assertFalse(p["hardware_boot_verified"])

    def test_reject_missing_level_and_wrong_manifest_and_types(self):
        with self.assertRaises(ValueError):
            inspect(self.root)
        self.put("system", "compatibility_matrix.7.xml", '<compatibility-matrix type="device" level="7"/>')
        with self.assertRaises(ValueError):
            inspect(self.root)
        self.put("vendor", "manifest.xml", '<manifest type="framework" target-level="3"/>')
        with self.assertRaises(ValueError):
            inspect(self.root)

    def test_reject_nonstandard_xml_entities(self):
        self.put("vendor", "manifest.xml", '<!DOCTYPE manifest [<!ENTITY x "3">]><manifest type="device" target-level="&x;"/>')
        with self.assertRaises(ValueError):
            inspect(self.root)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path, nargs="?")
    p.add_argument("--self-test", action="store_true")
    args = p.parse_args()
    if args.self_test:
        result = unittest.main(argv=[__file__], exit=False).result
        return 0 if result.wasSuccessful() else 1
    if args.root is None:
        p.error("supply the extracted VINTF metadata root")
    try:
        result = inspect(args.root)
    except (OSError, ValueError, ET.ParseError) as exc:
        p.exit(2, f"preflight incomplete: {exc}\n")
    print(json.dumps(result, indent=2))
    return 0 if result["framework_exact_level_files"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
