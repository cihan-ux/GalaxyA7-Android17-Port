#!/usr/bin/env python3
"""Inspect a pinned raw ext4 GSI off-device and emit compatibility metadata.

Read-only filesystem checks. Never modifies the image or exports an A7 flash
artifact when compatibility is blocked. No ADB or platform build required.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]


def ext_dimensions(header, image_size):
    if len(header) != 1024 or header[56:58] != b'\x53\xef':
        raise ValueError('Expected a raw ext filesystem superblock')
    log = struct.unpack_from('<I', header, 24)[0]
    if log > 2:
        raise ValueError('Filesystem block size is outside the reviewed 1/2/4 KiB range')
    block_size = 1024 << log
    blocks = struct.unpack_from('<I', header, 4)[0]
    if struct.unpack_from('<I', header, 96)[0] & 0x80:
        blocks |= struct.unpack_from('<I', header, 336)[0] << 32
    if blocks == 0 or blocks * block_size > image_size:
        raise ValueError('Filesystem extends beyond image')
    return {'block_size': block_size, 'filesystem_bytes': blocks * block_size,
            'image_bytes': image_size}


def assess(profile, vndk_versions, diagnostics=None):
    blockers = []
    kernel = (diagnostics or {}).get('kernel_release') or profile['stock_kernel_release']
    match = re.match(r'^(\d+)\.(\d+)\.', kernel)
    if not match or tuple(map(int, match.groups())) < (5, 10):
        blockers.append('Android 17 reviewed NetBpfLoad requires >=5.10; stock kernel is ' + kernel)
    flags = (diagnostics or {}).get('kernel_config', {})
    for flag in ('CONFIG_BPF', 'CONFIG_BPF_SYSCALL', 'CONFIG_BPF_JIT'):
        state = flags.get(flag, 'unknown')
        if state == 'n':
            blockers.append(flag + ' disabled in reported kernel; configuration alone cannot satisfy the loader')
        elif state != 'y':
            blockers.append(flag + ' unverified; require matching kernel config and runtime BPF validation')
    if profile['vendor_vndk'] not in vndk_versions:
        blockers.append('Image has no reviewed VNDK ' + str(profile['vendor_vndk']) + ' package')
    if not diagnostics or diagnostics.get('layout', {}).get('gsi_variant', 'unresolved') == 'unresolved':
        blockers.append('GSI userspace/Binder/root-layout combination unresolved')
    capacity = (diagnostics or {}).get('physical_system_partition_bytes')
    if not isinstance(capacity, int) or isinstance(capacity, bool) or capacity <= 0:
        blockers.append('Exact physical system partition size unknown; df is filesystem capacity only')
    elif capacity < profile['image_bytes']:
        blockers.append('Image exceeds reported system partition size')
    elif (diagnostics or {}).get('physical_system_partition_source') != 'by-name SYSTEM + sysfs 512-byte sectors':
        blockers.append('Reported partition size lacks reviewed measurement provenance')
    blockers.extend(['Stock vendor HAL/VINTF/native-library compatibility unverified',
                     'VNDKLite handling and complete SELinux policy unverified',
                     'Boot and hardware not tested'])
    return {'blockers': blockers, 'flash_ready': False, 'gsi_variant': 'unresolved',
            'tuning_applied': False, 'image_exported': False}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--image', type=Path, required=True)
    p.add_argument('--profile', type=Path, default=ROOT / 'config/a7-gsi.json')
    p.add_argument('--diagnostics', type=Path)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--debugfs', default='debugfs')
    p.add_argument('--e2fsck', default='e2fsck')
    args = p.parse_args()
    try:
        if args.output.exists():
            raise ValueError('Output exists; choose a new filename')
        profile = json.loads(args.profile.read_text())
        image = args.image.resolve()
        if not image.is_file() or image.stat().st_size != profile['image_bytes']:
            raise ValueError('Wrong image size or missing regular image file')
        digest = hashlib.sha256()
        with image.open('rb') as f:
            while chunk := f.read(1024 * 1024):
                digest.update(chunk)
            f.seek(1024)
            dimensions = ext_dimensions(f.read(1024), profile['image_bytes'])
        if digest.hexdigest() != profile['image_sha256']:
            raise ValueError('Raw image SHA-256 does not match pinned candidate')
        fsck = subprocess.run([args.e2fsck, '-f', '-n', str(image)],
                              capture_output=True, text=True, timeout=180)
        if fsck.returncode != 0:
            raise ValueError('Read-only filesystem verification failed: exit ' + str(fsck.returncode))

        def debug(command):
            result = subprocess.run([args.debugfs, '-R', command, str(image)],
                                    capture_output=True, text=True, timeout=60)
            if result.returncode or 'not found' in result.stderr.lower():
                raise ValueError('Image path inspection failed')
            return result.stdout

        props = dict(re.findall(r'^([a-z0-9._]+)=(.*)$', debug('cat /system/build.prop'), re.M))
        if props.get('ro.build.version.sdk') != '37' or props.get('ro.build.version.release') != '17':
            raise ValueError('Image does not identify Android 17 / SDK 37')
        listing = debug('ls -l /system/system_ext/apex') + debug('ls -l /system/apex')
        vndk = sorted({int(v) for v in re.findall(r'com\.android\.vndk\.v(\d+)\.(?:c?apex)', listing)})
        with tempfile.TemporaryDirectory() as tmp:
            executable = Path(tmp) / 'init'
            debug('dump /system/bin/init ' + str(executable))
            elf = executable.read_bytes()[:20]
            if elf[:6] != b'\x7fELF\x02\x01' or struct.unpack_from('<H', elf, 18)[0] != 183:
                raise ValueError('Expected a 64-bit little-endian AArch64 init ELF')
        diagnostics = json.loads(args.diagnostics.read_text()) if args.diagnostics else None
        report = {'schema': 1, 'candidate_sha256': digest.hexdigest(),
                  'filesystem_integrity': 'e2fsck -fn passed', 'dimensions': dimensions,
                  'android_release': '17', 'sdk': 37, 'init_elf': 'AArch64 ELF64',
                  'image_abi_list': props.get('ro.system.product.cpu.abilist', ''),
                  'vndk_packages': vndk, **assess(profile, vndk, diagnostics)}
        with args.output.open('x') as f:
            json.dump(report, f, indent=2); f.write('\n')
        print(json.dumps(report, indent=2))
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        print('Preparation failed: ' + str(error), file=sys.stderr)
        return 2
    return 0  # Successful inspection, NOT a compatibility or build-success verdict.


if __name__ == '__main__':
    sys.exit(main())
