"""Check A7 lab DTB header against the observed map and archived boot spans."""
from io import BytesIO
from pathlib import Path
import struct
import sys

from a7_fdt_reservations import inspect
from check_a7_dynamic_lab import canonical
from check_a7_legacy_boot_evidence import analyze, contains, overlaps
from check_a7_rev05_memory_dtb import load_reference, require


def verify(blob):
    report = inspect(BytesIO(blob))
    total, _, _, offset = struct.unpack_from(">4I", blob, 4)
    require(total == len(blob), "DTB size mismatch")
    require(report["header_entries"] == 1, "expected exactly one reservation")
    start, size = struct.unpack_from(">QQ", blob, offset)
    require((start, size) == (0xe0000000, 13 << 20), "wrong reservation")
    ram, fixed = load_reference()
    require(contains(ram.values(), start, start + size), "outside RAM")
    old = analyze()
    rd, snap = old["previous_initrd"], old["legacy_snapshot"]
    other = list(fixed.values()) + [
        (int(rd["start"], 16), rd["size_bytes"]),
        (int(snap["bootarg_base"], 16), snap["source_derived_bytes"]),
        (0x8a000000, 163527),  # previous FDT-sized memblock range
        (0x8015c000, 0x81b02000 - 0x8015c000),  # previous kernel area
    ]
    require(not overlaps(start, start + size, other), "archived range overlap")


def check_pair(base, candidate):
    blob = Path(candidate).read_bytes()
    verify(blob)
    expected = canonical(base).splitlines()
    actual = canonical(candidate).splitlines()
    require([line for line in actual if not line.startswith(b"/memreserve/")]
            == expected, "non-reservation differences")
    offset = struct.unpack_from(">I", blob, 16)[0]
    for start, size in [(0, 0), (0xe0001000, 13 << 20), (0xe0000000, 12 << 20)]:
        bad = bytearray(blob)
        struct.pack_into(">QQ", bad, offset, start, size)
        try:
            verify(bad)
        except ValueError:
            continue
        raise ValueError("invalid reservation accepted")
    print("13 MiB header OK, inherited tree unchanged, three corruptions rejected")
    print("Only archived layout checked. No Linux 6.15 load addresses proven.")


if __name__ == "__main__":
    check_pair(*sys.argv[1:])
