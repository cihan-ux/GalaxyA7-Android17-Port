"""Read-only DT memory evidence tests; never call a phone."""
import struct
import unittest
from tools.collect_a7_memory import ROOT, ranges, list_names, collect

def pack(*values):
    return struct.pack(">" + "I" * len(values), *values)

def fixture():
    r = ROOT
    props = {
        r + "/#address-cells": pack(2), r + "/#size-cells": pack(1),
        r + "/memory@80000000/device_type": b"memory\0",
        r + "/memory@80000000/reg": pack(0, 0x80000000, 0x3d500000),
        r + "/memory@880000000/device_type": b"memory\0",
        r + "/memory@880000000/reg": pack(8, 0x80000000, 0),
        r + "/reserved-memory/#address-cells": pack(2),
        r + "/reserved-memory/#size-cells": pack(1),
        r + "/reserved-memory/modem_if/reg": pack(0, 0xf5400000, 0x8800000),
        r + "/reserved-memory/crypto/size": pack(0x2000000),
        r + "/model_info-hw_rev": pack(3),
        r + "/model_info-hw_rev_end": pack(255),
        r + "/serial-number": b"PRIVATE",
    }
    def ls(path):
        prefix = path + "/"
        names = sorted({p[len(prefix):].split("/")[0] for p in props if p.startswith(prefix)})
        return ("\n".join(names) + "\n").encode() if names else None
    return props, ls

class MemoryDiagnosticsTests(unittest.TestCase):
    def test_source_cells_and_dynamic_reserved(self):
        props, ls = fixture()
        report = collect(props.get, ls)
        self.assertEqual(report["declared_ram_bytes"], 0x3d500000)
        self.assertEqual(report["memory"][1]["ranges"][0]["start"], "0x880000000")
        self.assertEqual(report["reserved"][0]["dynamic_size_bytes"], 0x2000000)
        self.assertEqual(report["reserved"][1]["ranges"][0]["size_bytes"], 0x8800000)
        self.assertEqual(report["selector"]["model_info-hw_rev_end"], 255)
        self.assertNotIn("PRIVATE", repr(report))
        self.assertFalse(report["boot_ready"])
    def test_missing_or_overlapping_evidence_not_totalled(self):
        props, ls = fixture()
        props[ROOT + "/memory@880000000/reg"] = pack(0, 0x80001000, 4096)
        self.assertIsNone(collect(props.get, ls)["declared_ram_bytes"])
        props[ROOT + "/memory@880000000/reg"] = b"invalid"
        self.assertIsNone(collect(props.get, ls)["declared_ram_bytes"])
        self.assertIsNone(collect(lambda path: None, lambda path: None)["declared_ram_bytes"])
    def test_invalid_widths_and_node_names(self):
        for raw in (b"", b"abc", pack(0xffffffff, 2)):
            with self.assertRaises(ValueError):
                ranges(raw, 1, 1)
        for raw in (b"../private\n", b"..\n", b"a;id\n", b"a\na\n"):
            with self.assertRaises(ValueError):
                list_names(raw)
        self.assertEqual(list_names(b"#interrupt-cells\nmemory@80000000\n"),
                         ["#interrupt-cells", "memory@80000000"])

    def test_large_a7_root_listing(self):
        props, ls = fixture()
        for i in range(180):
            props[ROOT + "/peripheral-long-name@" + format(i, "x") + "/name"] = b"unused"
        report = collect(props.get, ls)
        self.assertEqual(report["declared_ram_bytes"], 0x3d500000)
        self.assertFalse(report["boot_ready"])
        with self.assertRaises(ValueError):
            list_names(("\n".join("node" + str(i) for i in range(513)) + "\n").encode())
