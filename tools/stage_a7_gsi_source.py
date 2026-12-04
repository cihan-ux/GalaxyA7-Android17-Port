#!/usr/bin/env python3
"""Stage a minimal GSI source delta from a verified upstream base.mk.

Writes a NEW output directory, preserving the source checkout. This checks
file provenance and patch applicability; it does not run Android make/Soong.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
BASE_BLOB = '56d03d3e737a535ba674fc5624bea11a80b0351f'
REVISION = 'ad694645eb591f00b3acced10b546397812435ec'


def verify_base(data):
    blob = hashlib.sha1(b'blob ' + str(len(data)).encode() + b'\0' + data).hexdigest()
    if blob != BASE_BLOB:
        raise ValueError('base.mk differs from reviewed Treble pin; refusing to patch')


def stage(base, output):
    data = base.read_bytes()
    verify_base(data)
    output.mkdir()  # Refuse overwrite, including partially staged trees.
    (output / 'base.mk').write_bytes(data)
    patch = ROOT / 'port/gsi/0001-require-policy-validation-and-adb-auth.patch'
    subprocess.run(['git', 'apply', '--check', str(patch)], cwd=output, check=True)
    subprocess.run(['git', 'apply', str(patch)], cwd=output, check=True)
    changed = (output / 'base.mk').read_text()
    if 'SELINUX_IGNORE_NEVERALLOWS := false' not in changed or 'ro.adb.secure=1' not in changed:
        raise ValueError('Staged source missed intended enforcement/authentication settings')
    shutil.copyfile(ROOT / 'port/gsi/a7-gsi-vanilla.mk', output / 'a7-gsi-vanilla.mk')
    metadata = {'upstream_repository': 'cawilliamson/android_device_phh_treble',
                'upstream_revision': REVISION, 'upstream_base_git_blob': BASE_BLOB,
                'modified_base_sha256': hashlib.sha256((output / 'base.mk').read_bytes()).hexdigest(),
                'extra_vndk_versions': [29], 'android_build_run': False,
                'policy_compile_passed': False, 'kernel_backports_implemented': False,
                'hardware_boot_tested': False}
    (output / 'source-metadata.json').write_text(json.dumps(metadata, indent=2) + '\n')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--base-mk', type=Path, required=True)
    p.add_argument('--output-tree', type=Path, required=True)
    args = p.parse_args()
    try:
        stage(args.base_mk.resolve(), args.output_tree.resolve())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print('Source staging failed: ' + str(error), file=sys.stderr)
        return 2
    print('Source delta staged; Android product selection and policy compilation remain untested.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
