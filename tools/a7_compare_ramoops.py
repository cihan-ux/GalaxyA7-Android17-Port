"""Compare five A7 sysfs parameters from stdin with the legacy source model.
Run python3 tools/a7_compare_ramoops.py < params.txt (one name=value per line).
Accept only decimal or hex. Exit 0 for agreement, 1 for mismatch, 2 for missing
or invalid evidence. No hardware access. Agreement never authorizes a DT change.
"""
import json
import re
import sys
import unittest

from check_a7_legacy_boot_evidence import analyze


def compare(data):
    ref = analyze()["source_derived_ramoops"]
    expected = dict(mem_address=int(ref["address"], 16), mem_size=ref["bytes"],
                    record_size=ref["record_size"], pmsg_size=ref["pmsg_size"],
                    console_size=ref["console_size"])
    seen = {}
    for line in data.splitlines():
        m = re.fullmatch(r"([a-z_]+)=(0[xX][0-9a-fA-F]{1,16}|[0-9]{1,20})", line.strip())
        if not m or m[1] not in expected or m[1] in seen:
            raise ValueError("invalid, unknown or duplicate parameter")
        value = int(m[2], 16 if m[2].lower().startswith("0x") else 10)
        if value >= 2**64:
            raise ValueError("parameter exceeds uint64")
        seen[m[1]] = value
    if seen.keys() != expected.keys():
        raise ValueError("missing: " + ", ".join(sorted(expected.keys() - seen.keys())))
    diff = {k: {"expected": v, "observed": seen[k]}
            for k, v in expected.items() if seen[k] != v}
    return {"matches_legacy_model": not diff, "differences": diff,
            "reset_persistence_verified": False, "boot_ready": False}


class TestComparison(unittest.TestCase):
    def test_a7_live_20261217(self):
        # Owner's SM-A750F, /sys/module/ramoops/parameters, decimal as read.
        observed = """mem_address=2453667840
mem_size=32768
record_size=16384
pmsg_size=16384
console_size=0
"""
        result = compare(observed)
        self.assertTrue(result["matches_legacy_model"], result["differences"])
        self.assertFalse(result["reset_persistence_verified"])
        self.assertFalse(result["boot_ready"])

    def test_parameters(self):
        sample = ("mem_address=0x92400000\nmem_size=32768\nrecord_size=16384\n"
                  "pmsg_size=16384\nconsole_size=0\n")
        self.assertTrue(compare(sample)["matches_legacy_model"])
        self.assertFalse(compare(sample)["boot_ready"])
        self.assertIn("mem_address", compare(sample.replace("0x92400000", "0"))["differences"])
        for invalid in ("", sample + "mem_size=1", sample + "other=0",
                        sample.replace("32768", "-1"), sample.replace("32768", str(2**64))):
            with self.assertRaises(ValueError):
                compare(invalid)


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        unittest.main(argv=[sys.argv[0]])
    try:
        report = compare(sys.stdin.read())
    except ValueError as exc:
        print(exc, file=sys.stderr)
        sys.exit(2)
    print(json.dumps(report, indent=2))
    sys.exit(0 if report["matches_legacy_model"] else 1)
