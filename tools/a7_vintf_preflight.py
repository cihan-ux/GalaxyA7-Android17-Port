#!/usr/bin/env python3
"""Offline A7 Android 17 target-files ZIP preflight, using Lineage 24 host tools.

Run: python3 tools/a7_vintf_preflight.py trusted-target_files.zip
Use only a trusted build. Put check_target_files_vintf and dependencies on PATH.
Run synthetic tests with --self-test. No ADB or flashing. Exit 2 means incomplete
input or unavailable tooling. A pass applies only to the supplied build metadata.
"""
import argparse
import io
from pathlib import Path
import re
import subprocess
import sys
import unittest
import zipfile


def inspect(archive):
    names = archive.namelist()
    if len(names) != len(set(names)):
        raise ValueError("duplicate ZIP entries")

    def read(name, limit=2**20):
        info = archive.getinfo(name)
        if not 0 < info.file_size <= limit:
            raise ValueError("empty or oversized " + name)
        return archive.read(info).decode("utf-8").strip()

    misc = read("META/misc_info.txt")
    flags = re.findall(r"(?m)^\s*vintf_enforce\s*=\s*([^\r\n]*)", misc)
    if [x.strip() for x in flags] != ["true"]:
        raise ValueError("require a single vintf_enforce=true")
    props = read("VENDOR/build.prop")
    if not re.search(r"(?m)^ro\.product\.first_api_level=[1-9]\d*\s*$", props):
        raise ValueError("missing vendor first API level")
    if not re.search(r"(?m)^ro\.product\.(?:vendor\.)?device=a7y18lte\s*$", props):
        raise ValueError("expected a7y18lte vendor device")
    version = read("META/kernel_version.txt")
    match = re.fullmatch(r"(\d+)\.(\d+)\.\d+(?:[-+].*)?", version)
    if not match:
        raise ValueError("invalid kernel version")
    if tuple(map(int, match.groups())) < (5, 10):
        raise ValueError("below pinned Android 17.0 NetBpfLoad minimum 5.10")
    config = read("META/kernel_configs.txt", 8 << 20)
    if "CONFIG_BPF_SYSCALL=y" not in config.splitlines():
        raise ValueError("BPF syscall support missing")
    return version


class Tests(unittest.TestCase):
    def check(self, **changes):
        data = dict(misc_info="vintf_enforce=true", kernel_version="6.15.0-rc1",
                    kernel_configs="CONFIG_BPF_SYSCALL=y")
        data.update(changes)
        with zipfile.ZipFile(io.BytesIO(), "w") as z:
            z.writestr("VENDOR/build.prop", "ro.product.vendor.device=a7y18lte\n"
                       "ro.product.first_api_level=26\n")
            for key, value in data.items():
                if value is not None:
                    z.writestr("META/" + key + ".txt", value)
            return inspect(z)

    def test_metadata(self):
        self.assertEqual(self.check(), "6.15.0-rc1")
        for case in (dict(misc_info="vintf_enforce=false"),
                     dict(kernel_version="4.4.302"), dict(kernel_version=None),
                     dict(kernel_configs="# CONFIG_BPF_SYSCALL is not set"),
                     dict(misc_info="vintf_enforce=true\nvintf_enforce=false")):
            with self.subTest(case=case), self.assertRaises((ValueError, KeyError)):
                self.check(**case)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    path = parser.parse_args().target.resolve()
    try:
        with zipfile.ZipFile(path) as archive:
            version = inspect(archive)
        print("Kernel metadata:", version, flush=True)
        return subprocess.run(["check_target_files_vintf", str(path)]).returncode
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as error:
        print("Preflight incomplete:", error, file=sys.stderr)
        return 2


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(main())
