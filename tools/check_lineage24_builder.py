#!/usr/bin/env python3
"""Read-only host/checkout preflight; never sync, build, or flash."""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import shutil
import sys

GIB = 1024 ** 3
LUNCH_CHOICE = 'lineage_a7y18lte-trunk_staging-userdebug'
REQUIRED = (
    '.repo/manifest.xml', 'build/envsetup.sh', 'build/make/core/Makefile',
    'build/soong/soong_ui.bash', 'frameworks/base/Android.bp',
    'system/core/Android.bp', 'vendor/lineage/config/common_full_phone.mk',
    'device/samsung/a7y18lte/AndroidProducts.mk',
    'device/samsung/a7y18lte/BoardConfig.mk',
    'device/samsung/exynos7885-common/BoardConfigCommon.mk',
    'vendor/samsung/a7y18lte/a7y18lte-vendor.mk',
)


def declares_lunch_choice(source):
    """Find the choice in an active COMMON_LUNCH_CHOICES assignment."""
    values = []
    active = False
    for raw_line in source.splitlines():
        line = raw_line.split('#', 1)[0].strip()
        if not line:
            continue
        if not active:
            match = re.match(r'^COMMON_LUNCH_CHOICES\s*(?::=|\+=|=)\s*(.*)$', line)
            if not match:
                continue
            segment = match.group(1)
        else:
            segment = line
        continuation = segment.endswith('\\')
        values.append(segment[:-1].strip() if continuation else segment)
        if continuation:
            active = True
            continue
        if LUNCH_CHOICE in ' '.join(values).split():
            return True
        values = []
        active = False
    return False


def ram_limit():
    limits = []
    for line in Path('/proc/meminfo').read_text().splitlines():
        if line.startswith('MemTotal:'):
            limits.append(int(line.split()[1]) * 1024)
    # Check the current cgroup and all its parents on unified cgroup v2.
    for line in Path('/proc/self/cgroup').read_text().splitlines():
        if line.startswith('0::'):
            base = Path('/sys/fs/cgroup')
            current = base / line[3:].lstrip('/')
            for group in (current, *current.parents):
                if group != base and base not in group.parents:
                    break
                file = group / 'memory.max'
                if file.is_file():
                    value = file.read_text().strip()
                    if value.isdecimal():
                        limits.append(int(value))
    if not limits:
        raise RuntimeError('Cannot determine memory capacity')
    return min(limits)


def evaluate(root, mode, min_disk_gib, min_ram_gib):
    checks = {}
    checks['linux_x86_64'] = platform.system() == 'Linux' and platform.machine() == 'x86_64'
    checks['checkout_root_exists'] = root.is_dir()
    disk = shutil.disk_usage(root).free if root.is_dir() else 0
    ram = ram_limit() if platform.system() == 'Linux' else 0
    checks['disk_budget'] = disk >= min_disk_gib * GIB
    checks['ram_budget'] = ram >= min_ram_gib * GIB
    missing_tools = [name for name in ('git', 'repo', 'python3', 'bash', 'make', 'zip', 'unzip') if not shutil.which(name)]
    checks['basic_tools'] = not missing_tools
    missing_paths = []
    product_declaration_found = None
    if mode == 'existing':
        missing_paths = [p for p in REQUIRED if not (root / p).is_file()]
        checks['minimum_checkout_paths'] = not missing_paths
        product = root / 'device/samsung/a7y18lte/AndroidProducts.mk'
        product_declaration_found = (
            product.is_file() and declares_lunch_choice(
                product.read_text(errors='replace')
            )
        )
        checks['android17_product_declaration'] = product_declaration_found
    return {'mode': mode, 'root': str(root), 'disk_free_gib': round(disk / GIB, 2),
            'effective_ram_gib': round(ram / GIB, 2), 'cpu_count': os.cpu_count(),
            'min_disk_gib': min_disk_gib, 'min_ram_gib': min_ram_gib,
            'missing_tools': missing_tools, 'missing_paths': missing_paths,
            'android17_product_declaration_found': product_declaration_found,
            'target_selection_status': 'not_run',
            'target_selection_verified': False,
            'target_product': None,
            'target_selection_command': (
                'source build/envsetup.sh && lunch ' + LUNCH_CHOICE
                + ' && get_build_var TARGET_PRODUCT'
            ),
            'checks': checks, 'ready_for_next_review': all(checks.values()),
            'scope': ('Resource, minimum-path and product-declaration checks only. '
                      'A matching product declaration does not verify lunch selection '
                      'or TARGET_PRODUCT. No platform revision, dependency closure, '
                      'kernel, VINTF, SELinux, ROM or phone validation.')}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', type=Path)
    parser.add_argument('--mode', choices=('fresh', 'existing'), default='fresh')
    parser.add_argument('--min-disk-gib', type=int, help='Explicit project disk budget; required for existing checkout')
    parser.add_argument('--min-ram-gib', type=int, default=64)
    args = parser.parse_args()
    if args.mode == 'existing' and args.min_disk_gib is None:
        parser.error('--mode existing requires an explicit remaining disk budget')
    disk = 400 if args.min_disk_gib is None else args.min_disk_gib
    if disk <= 0 or args.min_ram_gib <= 0:
        parser.error('Budgets must be positive')
    try:
        report = evaluate(args.root.resolve(), args.mode, disk, args.min_ram_gib)
    except (OSError, RuntimeError) as exc:
        print(str(exc), file=sys.stderr)
        return 2
    print(json.dumps(report, indent=2))
    return 0 if report['ready_for_next_review'] else 1


if __name__ == '__main__':
    sys.exit(main())
