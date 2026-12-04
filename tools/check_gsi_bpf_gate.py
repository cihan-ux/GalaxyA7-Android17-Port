#!/usr/bin/env python3
"""Read-only static gate check for the reviewed October Android 17 GSI.

Requires its extracted netbpfload ELF and a kernel Makefile/config. Exit 1
means a known incompatibility; 2 means the inputs cannot be verified.
No execution, image modification, property override, or phone access occurs.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

try:
    from .check_android17_netbpf_gate import kernel_version
except ImportError:
    from check_android17_netbpf_gate import kernel_version

REVIEWED_SHA256 = '826016e6a73d1d55f5185e56d5eb79c13d6c1283a790838a6d6d566495dcc18e'


def verify_first_gate(binary):
    if hashlib.sha256(binary).hexdigest() != REVIEWED_SHA256:
        raise ValueError('Unreviewed netbpfload digest; do not infer gate compatibility')
    # In this immutable ELF .text VA equals its file offset. The .gnu_debugdata
    # symbol table identifies main at 0x9ce0, with doLoad inlined into it.
    # kernelVer is loaded from 0x180e8 into w22 just before this sequence.
    words = struct.unpack_from('<4I', binary, 0xa118)
    if words != (0xb940e916, 0x53107ec8, 0x7110211f, 0x54000a29):
        raise ValueError('Reviewed load/LSR/CMP/B.LS sequence differs')
    if struct.unpack_from('<I', binary, 0xa280)[0] != 0x52800060:
        raise ValueError('Reviewed return-3 instruction differs')
    diagnostic = b'Android S & T require kernel 4.9.\0'
    if binary[0x24e0:0x24e0+len(diagnostic)] != diagnostic:
        raise ValueError('Reviewed kernel diagnostic differs')
    return {'minimum_major_minor': [4, 9], 'diagnostic': diagnostic[:-1].decode(),
            'exit_status': 3, 'comparison_va': '0xa118..0xa124',
            'failure_va': '0xa268..0xa280',
            'scope': 'First kernel gate, normal initial loader entry only'}


def config_setting(config, name):
    values = re.findall(rf'^{re.escape(name)}=(\S+)$', config, re.M)
    disabled = re.findall(rf'^# {re.escape(name)} is not set$', config, re.M)
    if len(values) + len(disabled) != 1:
        raise ValueError(f'Missing or ambiguous evaluated config setting {name}')
    return values[0] if values else 'n'


def report(binary, makefile, config):
    gate = verify_first_gate(binary)
    version = kernel_version(makefile)
    syscall = config_setting(config, 'CONFIG_BPF_SYSCALL')
    version_pass = list(version[:2]) >= gate['minimum_major_minor']
    return {'netbpfload_sha256': REVIEWED_SHA256,
            'kernel_makefile_version': '.'.join(map(str, version)),
            'first_kernel_gate': gate, 'first_kernel_gate_pass': version_pass,
            'CONFIG_BPF_SYSCALL': syscall,
            'blocked': not version_pass or syscall != 'y',
            'full_android17_bpf_compatibility_verified': False,
            'phone_boot_tested': False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--netbpfload', required=True, type=Path)
    parser.add_argument('--kernel-makefile', required=True, type=Path)
    parser.add_argument('--kernel-config', required=True, type=Path)
    args = parser.parse_args()
    try:
        result = report(args.netbpfload.read_bytes(), args.kernel_makefile.read_text(),
                        args.kernel_config.read_text())
    except (OSError, ValueError, struct.error) as error:
        print(f'ERROR: {error}', file=sys.stderr)
        return 2
    print(json.dumps(result, indent=2))
    return 1 if result['blocked'] else 0


if __name__ == '__main__':
    sys.exit(main())
