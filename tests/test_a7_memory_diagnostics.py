"""Read-only DT memory evidence tests; never call a phone."""
import struct
import unittest
from tools.collect_a7_memory import ROOT, ranges, list_names, collect, live_header_reservations, collect_local_boot, safe_dt_path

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

    def test_dynamic_constraints_and_flags(self):
        props, ls = fixture()
        p = ROOT + "/reserved-memory/crypto/"
        props[p + "no-map"] = b""
        props[p + "reusable"] = b"malformed"
        props[p + "alignment"] = pack(0x100000)
        props[p + "alloc-ranges"] = pack(0, 0xc0000000, 0x40000000)
        node = collect(props.get, ls)["reserved"][0]
        self.assertIs(node["no_map"], True)
        self.assertIsNone(node["reusable"])
        self.assertEqual(node["alignment_bytes"], 0x100000)
        self.assertEqual(node["allocation_ranges"], [{"start": "0xc0000000", "size_bytes": 0x40000000}])
        self.assertIs(collect(props.get, ls)["reserved"][1]["no_map"], False)
        props[p + "alignment"] = pack(0, 0x400000)
        props[p + "ion,reusable"] = b""
        props[p + "ion,secure"] = b""
        node = collect(props.get, ls)["reserved"][0]
        self.assertEqual(node["alignment_cells"], 2)
        self.assertEqual(node["alignment_bytes"], 0x400000)
        self.assertTrue(node["ion_reusable"])
        self.assertTrue(node["ion_secure"])

    def test_sanitized_live_header_timer_and_console_data(self):
        # Valid header reservation table; struct/string payload is irrelevant.
        table = struct.pack(">QQQQ", 0xe0000000, 0xd00000, 0, 0)
        dtb = pack(0xd00dfeed, 80, 72, 76, 40, 17, 16, 0, 4, 4) + table + b"PRIVATE!"
        self.assertEqual(live_header_reservations(dtb),
                         [{"start": "0xe0000000", "size_bytes": 0xd00000}])
        props, ls = fixture()
        props[ROOT + "/timer/clock-frequency"] = pack(26000000)
        props[ROOT + "/timer/interrupts"] = pack(1, 13, 0xff01)
        props[ROOT + "/chosen/linux,initrd-start"] = pack(0x89000000)
        files = {
            "/sys/firmware/fdt": dtb,
            "/sys/module/ramoops/parameters/mem_address": b"0x92400000\n",
            "/sys/module/ramoops/parameters/mem_size": b"32768\n",
            "/sys/module/ramoops/parameters/pmsg_size": b"PRIVATE",
            "/proc/consoles": b"ram -W- (E) 5:1\nPRIVATE -W-\n",
            "/sys/devices/system/clocksource/clocksource0/current_clocksource": b"arch_sys_counter\n",
        }
        report = collect_local_boot(collect(props.get, ls), props.get,
                                    lambda path, n: files.get(path),
                                    lambda path: ["console-ramoops-0", "dmesg-ramoops-1", "SECRET"])
        self.assertEqual(report["timer"]["clock-frequency"], 26000000)
        self.assertEqual(report["chosen_initrd_fields"]["linux,initrd-start"], "0x89000000")
        self.assertEqual(report["ramoops_parameters"]["mem_address"], 0x92400000)
        self.assertEqual(report["ramoops_parameters"]["mem_size"], 32768)
        self.assertIsNone(report["ramoops_parameters"]["pmsg_size"])
        self.assertEqual(report["console_names"], ["ram", "other"])
        self.assertEqual(report["pstore_record_types"]["console"], 1)
        self.assertFalse(report["boot_ready"])
        self.assertNotIn("PRIVATE", repr(report))
        self.assertNotIn("SECRET", repr(report))

    def test_malformed_fdt_and_path_rejected(self):
        for data in (None, b"", b"x" * 40):
            with self.assertRaises(ValueError):
                live_header_reservations(data)
        table = struct.pack(">QQ", 0xe0000000, 0x1000)
        dtb = pack(0xd00dfeed, 64, 56, 60, 40, 17, 16, 0, 4, 4) + table + b"abcdefgh"
        with self.assertRaises(ValueError):
            live_header_reservations(dtb)  # missing terminator
        self.assertTrue(safe_dt_path(ROOT + "/#size-cells"))
        self.assertFalse(safe_dt_path(ROOT + "/../self"))
        self.assertFalse(safe_dt_path(ROOT + "-other"))
