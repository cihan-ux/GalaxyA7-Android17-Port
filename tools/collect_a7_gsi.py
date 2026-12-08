#!/usr/bin/env python3
"""Linux Mint: read-only USB ADB diagnostics, with an explicit output allowlist.

Never collects serial/IMEI, fingerprints, logs, accounts, EFS or binaries.
No root, pull, reboot, setprop, package changes, or partition writes.
"""
import argparse
import gzip
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET

PROPERTIES = (
    'ro.product.model', 'ro.product.device', 'ro.build.version.release',
    'ro.build.version.sdk', 'ro.product.cpu.abi', 'ro.product.cpu.abilist',
    'ro.product.cpu.abilist64', 'ro.vendor.product.cpu.abilist', 'ro.bionic.arch',
    'ro.treble.enabled', 'ro.vndk.version', 'ro.vndk.lite',
    'ro.build.system_root_image', 'ro.build.ab_update', 'ro.boot.dynamic_partitions',
    'ro.product.first_api_level', 'ro.boot.flash.locked', 'ro.boot.verifiedbootstate',
    'ro.apex.updatable',
)
CONFIG_FLAGS = (
    'CONFIG_ARM64', 'CONFIG_ANDROID_BINDER_IPC', 'CONFIG_ANDROID_BINDER_IPC_32BIT',
    'CONFIG_ANDROID_BINDER_DEVICES', 'CONFIG_COMPAT', 'CONFIG_BPF', 'CONFIG_BPF_SYSCALL',
    'CONFIG_BPF_JIT', 'CONFIG_CGROUP_BPF', 'CONFIG_NET_CLS_BPF', 'CONFIG_NET_ACT_BPF',
    'CONFIG_EXT4_FS', 'CONFIG_EROFS_FS', 'CONFIG_SECURITY_SELINUX',
    'CONFIG_ASHMEM', 'CONFIG_SECCOMP', 'CONFIG_OVERLAY_FS', 'CONFIG_BPF_EVENTS',
    'CONFIG_BPF_FS', 'CONFIG_CGROUPS',
)


def config_summary(path):
    with (gzip.open(path, 'rt') if path.suffix == '.gz' else path.open()) as f:
        text = f.read(8 * 1024 * 1024 + 1)
    if len(text) > 8 * 1024 * 1024:
        raise ValueError('Config exceeds inspection limit')
    result = {}
    for key in CONFIG_FLAGS:
        values = re.findall(r'^' + key + r'=(.+)$', text, re.M)
        if re.search(r'^# ' + key + r' is not set$', text, re.M):
            values.append('n')
        result[key] = values[0] if len(values) == 1 and re.fullmatch(
            r'[A-Za-z0-9_,"-]{1,128}', values[0]) else 'unknown'
    return result


def layout_assessment(props, flags, vendor_lib64):
    # A-only describes physical slots, not system-as-root or Binder/userspace ABI.
    abis = props.get('ro.product.cpu.abilist', '').split(',')
    if 'arm64-v8a' in abis and vendor_lib64 is True:
        arch = 'arm64_candidate'
    elif 'armeabi-v7a' in abis and vendor_lib64 is False:
        arch = '32bit_userspace_candidate'
    else:
        arch = 'unknown'
    binder32 = flags.get('CONFIG_ANDROID_BINDER_IPC_32BIT', 'unknown')
    binder = '32' if binder32 == 'y' else (
        '64' if flags.get('CONFIG_ARM64') == 'y' and binder32 == 'n' else 'unknown')
    return {'userspace_architecture': arch, 'binder_bits': binder,
            'physical_ab_reported': props.get('ro.build.ab_update') == 'true',
            'system_as_root_property': props.get('ro.build.system_root_image', 'unknown'),
            'dynamic_partitions_property': props.get('ro.boot.dynamic_partitions', 'unknown'),
            'vndklite_reported': props.get('ro.vndk.lite') == 'true',
            'gsi_variant': 'unresolved',
            'reason': 'Match ABI, Binder, boot ramdisk and image root layout; slot count alone is insufficient',
            'flash_ready': False}


def vintf_summary(paths):
    summaries = []
    for path in paths:
        if path.stat().st_size > 2 * 1024 * 1024:
            raise ValueError('VINTF file exceeds inspection limit')
        root = ET.parse(path).getroot()
        hals = []
        for hal in root.findall('hal'):
            name = hal.findtext('name', '')
            versions = [v.text or '' for v in hal.findall('version')]
            if root.tag == 'manifest' and hal.get('format', 'hidl') == 'hidl':
                for fqname in hal.findall('fqname'):
                    match = re.fullmatch(r'@([0-9]+[.][0-9]+)::[A-Za-z_][A-Za-z0-9_]*/[^/\s]+',
                                         (fqname.text or '').strip())
                    if match and match[1] not in versions:
                        versions.append(match[1])
            if not re.fullmatch(r'[A-Za-z0-9_.@+-]+', name):
                continue
            hals.append({'name': name, 'versions': [v for v in versions
                         if re.fullmatch(r'[0-9.-]+', v)]})
        level = root.get('target-level', '')
        summaries.append({'root': root.tag if root.tag in ('manifest', 'compatibility-matrix') else 'other',
                          'target_level': level if level.isdecimal() else 'unknown', 'hals': hals})
    return summaries


def mount_summary(text):
    result = []
    for line in (text or '').splitlines():
        left, separator, right = line.partition(' - ')
        cols, tail = left.split(), right.split()
        if not separator or len(cols) < 5 or len(tail) < 2:
            continue
        if cols[4] not in ('/', '/system', '/system_root', '/vendor', '/product', '/odm'):
            continue
        source = tail[1]
        kind = 'dm' if '/dm-' in source else 'mmc' if '/mmcblk' in source else 'other'
        result.append({'mountpoint': cols[4], 'filesystem': tail[0]
                       if tail[0] in ('ext4', 'erofs', 'tmpfs', 'rootfs', 'f2fs') else 'other',
                       'source_kind': kind})
    return result


# Resolve only the physical SYSTEM by-name alias. Sysfs size is in 512-byte
# sectors, regardless of logical block size. Never export the block name.
SYSTEM_SIZE_PROBE = """for p in /dev/block/by-name/SYSTEM /dev/block/platform/*/by-name/SYSTEM /dev/block/platform/*/*/by-name/SYSTEM; do
    [ -L "$p" ] || continue
    b=$(readlink -f "$p") || exit 1
    case "$b" in /dev/block/mmcblk*p*|/dev/block/sd*) ;; *) exit 1 ;; esac
    n=$(basename "$b")
    part=$(cat "/sys/class/block/$n/partition") || exit 1
    sectors=$(cat "/sys/class/block/$n/size") || exit 1
    printf '%s %s %s\\n' "$n" "$part" "$sectors"
done"""


def physical_system_bytes(text):
    """Reject malformed, conflicting, virtual and missing partition evidence."""
    entries = set()
    for line in (text or '').splitlines():
        m = re.fullmatch(r'(mmcblk[0-9]+p[0-9]+|sd[a-z]+[0-9]+) ([0-9]{1,9}) ([0-9]{1,15})', line)
        if not m:
            return None
        name, part, sectors = m.groups()
        if int(part) == 0 or int(sectors) == 0:
            return None
        if not name.endswith('p' + part) and not re.fullmatch(r'sd[a-z]+' + part, name):
            return None
        entries.add((name, int(part), int(sectors)))
    if len(entries) != 1:
        return None
    return next(iter(entries))[2] * 512


def collect(adb, flags):
    errors = []

    def run(name, args):
        try:
            p = subprocess.run([adb, '-d', 'shell', *args], capture_output=True,
                               text=True, timeout=15)
        except (OSError, subprocess.TimeoutExpired):
            errors.append(name + ': unavailable'); return None
        if p.returncode:
            errors.append(name + ': command failed'); return None
        return p.stdout.strip()

    props = {}
    for key in PROPERTIES:
        value = run(key, ['getprop', key])
        if value is not None and re.fullmatch(r'[A-Za-z0-9_.+,/: -]{0,128}', value):
            props[key] = value
    kernel = run('kernel_release', ['uname', '-r'])
    if kernel is not None and not re.fullmatch(r'[A-Za-z0-9_.+-]{1,128}', kernel):
        kernel = None
    selinux = run('selinux', ['getenforce'])
    selinux = selinux if selinux in ('Enforcing', 'Permissive', 'Disabled') else 'unknown'
    lib64 = run('vendor_lib64', ['sh', '-c', "'if [ -d /vendor/lib64 ]; then echo yes; else echo no; fi'"])
    lib64 = True if lib64 == 'yes' else False if lib64 == 'no' else None
    # Permission failures remain unknown; never escalate. Capacity is filesystem
    # capacity only and is never relabeled as physical partition bytes.
    df = run('system_df', ['df', '-k', '/system'])
    mounts = mount_summary(run('mount_layout', ['cat', '/proc/self/mountinfo']))
    fs_capacity = None
    if df:
        for line in df.splitlines()[1:]:
            cols = line.split()
            if len(cols) >= 6 and cols[1].isdigit():
                fs_capacity = int(cols[1]) * 1024
    capacity = physical_system_bytes(run('physical_system_size', ['sh', '-c', "'" + SYSTEM_SIZE_PROBE.replace("'", "'\\''") + "'"]))
    if capacity is None:
        errors.append('physical_system_size: no unique readable physical partition')
    return {'schema': 1, 'properties': props, 'kernel_release': kernel,
            'selinux': selinux, 'vendor_lib64_present': lib64, 'kernel_config': flags,
            'system_filesystem_capacity_bytes': fs_capacity,
            'physical_system_partition_bytes': capacity,
            'physical_system_partition_source': 'by-name SYSTEM + sysfs 512-byte sectors' if capacity is not None else 'unknown',
            'mounts': mounts,
            'layout': layout_assessment(props, flags, lib64), 'collection_errors': errors}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--adb', default='adb')
    p.add_argument('--config', type=Path, help='Local ~/A7-analysis/config.gz (optional)')
    p.add_argument('--manifest', type=Path, action='append', default=[])
    p.add_argument('--vintf-dir', type=Path)
    p.add_argument('--output', type=Path, required=True)
    args = p.parse_args()
    try:
        if args.output.exists():
            raise ValueError('Output exists; choose a new filename')
        flags = config_summary(args.config) if args.config else {}
        report = collect(args.adb, flags)
        files = args.manifest + (sorted(args.vintf_dir.rglob('*.xml')) if args.vintf_dir else [])
        report['vintf'] = vintf_summary(files)
        # Exclusive creation preserves existing reports, permissions minimize local exposure.
        import os
        fd = os.open(args.output, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        with os.fdopen(fd, 'w') as f:
            json.dump(report, f, indent=2); f.write('\n')
    except (OSError, ValueError, ET.ParseError) as error:
        print('Collection failed (' + type(error).__name__ + '); check local inputs/tool availability', file=sys.stderr)
        return 2
    print('Sanitized report saved. Review it before sharing; it contains no raw identifiers or binaries.')
    return 0 if report['properties'].get('ro.product.model') == 'SM-A750F' else 1


if __name__ == '__main__':
    sys.exit(main())
