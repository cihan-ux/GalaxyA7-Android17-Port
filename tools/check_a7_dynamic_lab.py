"""Compare a compiled dynamic A7 DTB against the validated fixed-only lab."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from check_a7_rev05_memory_dtb import REFERENCE, check, children, properties, prop, require


def canonical(path):
    return subprocess.check_output(["dtc", "-q", "-s", "-I", "dtb", "-O", "dts", str(path)])


def validate(base, dynamic):
    check(base)
    requests = json.loads(REFERENCE.read_text())["dynamic_requests"]
    require(set(requests) == {"crypto", "btabox_rmem", "video_stream"}, "request set")
    total = 0
    with tempfile.TemporaryDirectory() as tmp:
        stripped = Path(tmp) / "fixed.dtb"
        shutil.copyfile(dynamic, stripped)
        for name, values in requests.items():
            node = "/reserved-memory/" + name
            require(not children(dynamic, node), "unexpected child of " + node)
            require(properties(dynamic, node) == set(values), "unexpected properties: " + node)
            for key, raw in values.items():
                actual = bytes(int(v, 16) for v in prop(dynamic, node, key, "bx").split())
                require(actual == bytes.fromhex(raw), node + ": " + key)
            total += int.from_bytes(bytes.fromhex(values["size"]), "big")
            subprocess.run(["fdtput", "-r", str(stripped), node], check=True)
        require(total == 108 << 20, "wrong total")
        require(canonical(base) == canonical(stripped), "inherited DTB changed")
    print("A7 dynamic geometry OK: 108 MiB requested. No runtime placement verified.")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: check_a7_dynamic_lab.py fixed.dtb dynamic.dtb")
    try:
        validate(*sys.argv[1:])
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
