#!/usr/bin/env python3
"""Validate compiled A7 Rev05 memory lab DTB; never a boot authorization."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

REFERENCE = Path(__file__).resolve().parents[1] / "config/a7-live-rev05-memory-reference.json"


def decode_reg(raw):
    """Decode exactly two big-endian address cells and one size cell."""
    data = bytes.fromhex(raw)
    if len(data) != 12:
        raise ValueError("invalid reference reg: expected 12 bytes")
    return int.from_bytes(data[:8], "big"), int.from_bytes(data[8:], "big")


def load_reference(path=REFERENCE):
    data = json.loads(path.read_text())
    if (data.get("model"), data.get("revision"), data.get("boot_ready")) != ("SM-A750F", 5, False):
        raise ValueError("wrong memory reference identity")
    ram = {name: decode_reg(cells) for name, cells in data["memory"].items()}
    fixed = {name: decode_reg(cells) for name, cells in data["fixed_reservations"].items()}
    # The legacy live tree had one zero-size upper bank placeholder.
    ram = {name: pair for name, pair in ram.items() if pair[1]}
    if len(ram) != 3 or len(fixed) != 10:
        raise ValueError("incomplete Rev05 evidence")
    return ram, fixed


def require(condition, message):
    if not condition:
        raise ValueError(message)


def fdt(dtb, *args):
    return subprocess.check_output(["fdtget", *args[:1], dtb, *args[1:]],
                                   text=True, stderr=subprocess.PIPE).strip()


def prop(dtb, node, name, kind="s"):
    return subprocess.check_output(["fdtget", "-t", kind, dtb, node, name],
                                   text=True, stderr=subprocess.PIPE).strip()


def properties(dtb, node):
    return set(fdt(dtb, "-p", node).splitlines())


def children(dtb, node):
    return set(fdt(dtb, "-l", node).splitlines())


def reg(dtb, node):
    cells = [int(cell, 16) for cell in prop(dtb, node, "reg", "x").split()]
    require(len(cells) == 3, f"{node}: expected 2 address cells and 1 size cell")
    return (cells[0] << 32 | cells[1], cells[2])


def nonoverlapping(ranges, label):
    ordered = sorted(ranges)
    require(all(size > 0 for _, size in ordered), f"{label}: zero-sized range")
    for (base, size), (next_base, _) in zip(ordered, ordered[1:]):
        require(base + size <= next_base, f"{label}: overlapping ranges")


def check(dtb):
    RAM, FIXED = load_reference()
    require(prop(dtb, "/", "compatible") == "samsung,a7y18lte samsung,exynos7885",
            "not A7/Exynos7885")
    require(prop(dtb, "/", "model") ==
            "Samsung Galaxy A7 (2018) SM-A750F rev05 (memory research-only)",
            "wrong model")
    for prop_name, value in (("model_info-chip", "7885"),
                             ("model_info-hw_rev", "5"),
                             ("model_info-hw_rev_end", "5")):
        require(prop(dtb, "/", prop_name, "u") == value, f"wrong {prop_name}")
    for path in ("/", "/reserved-memory"):
        require(prop(dtb, path, "#address-cells", "u") == "2", "address cell mismatch")
        require(prop(dtb, path, "#size-cells", "u") == "1", "size cell mismatch")
    require("ranges" in properties(dtb, "/reserved-memory") and
            prop(dtb, "/reserved-memory", "ranges", "x") == "",
            "reserved-memory must use identity translation")
    root_children = children(dtb, "/")
    memory_nodes = {n for n in root_children if n == "memory" or n.startswith("memory@")}
    require(memory_nodes == set(RAM), "unexpected memory node set")
    actual_ram = {}
    for node, expected in RAM.items():
        path = "/" + node
        require(prop(dtb, path, "device_type") == "memory", f"wrong type: {path}")
        actual_ram[node] = reg(dtb, path)
        require(actual_ram[node] == expected, f"RAM mismatch: {path}")
    require(children(dtb, "/reserved-memory") == set(FIXED),
            "fixed reservation set mismatch")
    actual_fixed = {}
    for node, expected in FIXED.items():
        path = "/reserved-memory/" + node
        actual_fixed[node] = reg(dtb, path)
        require(actual_fixed[node] == expected, f"reservation mismatch: {path}")
        require("no-map" in properties(dtb, path), f"missing no-map: {path}")
        require(not ({"reusable", "size", "alignment", "alloc-ranges"} & properties(dtb, path)),
                f"unreviewed dynamic/reusable property: {path}")
        base, size = actual_fixed[node]
        require(any(start <= base and base + size <= start + length
                    for start, length in actual_ram.values()), f"outside RAM: {path}")
    nonoverlapping(actual_ram.values(), "RAM")
    nonoverlapping(actual_fixed.values(), "reserved-memory")
    # No newly enabled peripherals or invented console.
    soc = "/soc@0"
    for node in children(dtb, soc):
        if node.startswith(("mmc@", "serial@", "i2c@")):
            require(prop(dtb, soc + "/" + node, "status") == "disabled",
                    f"unexpected active peripheral: {node}")
    for path in ("/mailbox@11c40000", "/acpm-sram@2052000",
                 "/soc@0/i2c@13870000/touchscreen@50"):
        require(prop(dtb, path, "status") == "disabled", f"unexpected active {path}")
    if "chosen" in root_children:
        require(not ({"bootargs", "stdout-path", "linux,initrd-start", "linux,initrd-end"}
                     & properties(dtb, "/chosen")), "unexpected boot configuration")
    # Verify exact inherited core declarations from the pinned modern source,
    # not that the firmware or real silicon actually works.
    def cells(path, name):
        return tuple(int(c, 16) for c in prop(dtb, path, name, "x").split())

    mpidrs = (0x100, 0x101, 0x102, 0x103, 0x200, 0x201, 0, 1)
    cpu_types = dict(zip(mpidrs, ["arm,cortex-a53"] * 6 + ["arm,cortex-a73"] * 2))
    cpus = {n for n in children(dtb, "/cpus") if n.startswith("cpu@")}
    require(cpus == {f"cpu@{m:x}" for m in mpidrs}, "CPU node set mismatch")
    for mpidr, cpu_type in cpu_types.items():
        path = f"/cpus/cpu@{mpidr:x}"
        require(cells(path, "reg") == (mpidr,), f"CPU MPIDR mismatch: {path}")
        require(prop(dtb, path, "compatible") == cpu_type, f"CPU type mismatch: {path}")
        require(prop(dtb, path, "enable-method") == "psci", f"CPU lacks PSCI: {path}")
    require(prop(dtb, "/psci", "compatible") == "arm,psci", "PSCI binding mismatch")
    require(prop(dtb, "/psci", "method") == "smc", "PSCI method mismatch")
    for name, function_id in (("cpu_suspend", 0xc4000001), ("cpu_off", 0x84000002),
                              ("cpu_on", 0xc4000003)):
        require(cells("/psci", name) == (function_id,), f"PSCI function mismatch: {name}")
    require(prop(dtb, "/timer", "compatible") == "arm,armv8-timer", "timer mismatch")
    require(cells("/timer", "interrupts") ==
            (1, 13, 0xff08, 1, 14, 0xff08, 1, 11, 0xff08, 1, 10, 0xff08),
            "timer PPI/trigger mismatch")
    require("clock-frequency" not in properties(dtb, "/timer"),
            "unverified generic timer frequency override")
    gic = soc + "/interrupt-controller@12301000"
    require(prop(dtb, gic, "compatible") == "arm,gic-400", "GIC mismatch")
    require(cells(gic, "reg") == (0x12301000, 0x1000, 0x12302000, 0x2000,
                                  0x12304000, 0x2000, 0x12306000, 0x2000),
            "GIC register geometry mismatch")
    require(cells(gic, "interrupts") == (1, 9, 0xff04), "GIC maintenance IRQ mismatch")
    require(prop(dtb, "/fixed-rate-clocks/osc-clock", "clock-frequency", "u") ==
            "26000000", "oscillator mismatch")
    print(f"REV05_MEMORY_LAB_OK: {sum(n for _, n in actual_ram.values()) // (1024**2)} MiB RAM; "
          f"{len(actual_fixed)} fixed reservations ({sum(n for _, n in actual_fixed.values())} bytes)")
    print("Compiled declarations only. Dynamic/header reservations and physical boot unresolved.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dtb")
    try:
        check(parser.parse_args().dtb)
    except (ValueError, subprocess.CalledProcessError, OSError) as error:
        print(f"REV05_MEMORY_LAB_REJECTED: {error}", file=sys.stderr)
        sys.exit(1)
