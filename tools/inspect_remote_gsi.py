#!/usr/bin/env python3
"""Inspect a single-stream XZ GSI using bounded HTTP ranges, without flashing.

Checks XZ structural CRCs and the decompressed prefix. This does not verify
the full archive digest, Android version, vendor compatibility, or boot.
"""
import argparse
import json
import lzma
import struct
import urllib.request
import zlib

MAX_INDEX = 256 * 1024


def crc_ok(data):
    return len(data) >= 4 and zlib.crc32(data[:-4]) == int.from_bytes(data[-4:], 'little')


def read_vli(data, pos):
    value = 0
    for shift in range(0, 63, 7):
        if pos >= len(data):
            raise ValueError('Truncated XZ VLI')
        byte = data[pos]
        pos += 1
        value |= (byte & 127) << shift
        if not byte & 128:
            if shift and byte == 0:
                raise ValueError('Noncanonical XZ VLI')
            return value, pos
    raise ValueError('Oversized XZ VLI')


def index_size(footer):
    if (len(footer) != 12 or footer[-2:] != b'YZ'
            or zlib.crc32(footer[4:10]) != int.from_bytes(footer[:4], 'little')):
        raise ValueError('Invalid XZ footer or CRC')
    size = (int.from_bytes(footer[4:8], 'little') + 1) * 4
    if not 8 <= size <= MAX_INDEX:
        raise ValueError('XZ index exceeds bounded inspection limit')
    return size


def parse_index(data):
    if not crc_ok(data) or data[:1] != b'\0':
        raise ValueError('Invalid XZ index or CRC')
    payload = data[:-4]
    count, pos = read_vli(payload, 1)
    if count == 0 or count > len(payload) // 2:
        raise ValueError('Invalid XZ block count')
    unpacked = packed = 0
    for _ in range(count):
        block_size, pos = read_vli(payload, pos)
        raw_size, pos = read_vli(payload, pos)
        if block_size < 5:
            raise ValueError('Invalid XZ block size')
        packed += (block_size + 3) // 4 * 4
        unpacked += raw_size
    if len(payload) - pos > 3 or any(payload[pos:]):
        raise ValueError('Invalid XZ index padding')
    return count, packed, unpacked


def summarize(prefix, footer, index, archive_size):
    size = index_size(footer)
    if (prefix[:6] != b'\xfd7zXZ\0' or len(prefix) < 12
            or zlib.crc32(prefix[6:8]) != int.from_bytes(prefix[8:12], 'little')
            or prefix[6:8] != footer[8:10] or len(index) != size):
        raise ValueError('Invalid or mismatched XZ stream header/index')
    count, packed, unpacked = parse_index(index)
    if 12 + packed + size + 12 != archive_size:
        raise ValueError('XZ stream length mismatch (multistream/padding unsupported)')
    raw = lzma.LZMADecompressor(memlimit=128 * 1024 * 1024).decompress(
        prefix, max_length=4096)
    if len(raw) < 2048:
        raise ValueError('Insufficient decompressed prefix')
    fs = 'unknown'
    sparse_size = None
    if raw[:4] == bytes.fromhex('3aff26ed'):
        fs = 'android_sparse (inner filesystem not inspected)'
        magic, major, minor, file_hdr, chunk_hdr, block, blocks, chunks, crc = struct.unpack(
            '<IHHHHIIII', raw[:28])
        if major != 1 or file_hdr < 28 or chunk_hdr < 12 or not block or block % 4:
            raise ValueError('Invalid Android sparse header')
        sparse_size = block * blocks
    elif raw[1024:1028] == bytes.fromhex('e2e1f5e0'):
        fs = 'erofs'
    elif raw[1080:1082] == b'\x53\xef':
        fs = 'ext_family (ext2/3/4 not distinguished)'
    return {'archive_bytes': archive_size, 'xz_blocks': count,
            'xz_uncompressed_bytes': unpacked, 'filesystem': fs,
            'sparse_expanded_bytes': sparse_size, 'full_sha256_verified': False,
            'android_version_verified': False, 'phone_boot_tested': False}


def fetch_range(url, start, end, total):
    request = urllib.request.Request(url, headers={'Range': f'bytes={start}-{end}'})
    with urllib.request.urlopen(request, timeout=45) as response:
        if (response.status != 206 or response.headers.get('Content-Range')
                != f'bytes {start}-{end}/{total}'):
            raise ValueError('Server did not honor exact range; refusing full download')
        data = response.read(end - start + 2)
    if len(data) != end - start + 1:
        raise ValueError('Incorrect range body length')
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('url')
    parser.add_argument('--archive-bytes', type=int, required=True)
    args = parser.parse_args()
    total = args.archive_bytes
    if total < 65536 + MAX_INDEX + 24:
        parser.error('Archive is smaller than this bounded remote probe expects')
    footer = fetch_range(args.url, total - 12, total - 1, total)
    size = index_size(footer)
    index = fetch_range(args.url, total - 12 - size, total - 13, total)
    prefix = fetch_range(args.url, 0, 65535, total)
    report = summarize(prefix, footer, index, total)
    report.update(url=args.url, downloaded_bytes=len(prefix) + len(index) + len(footer))
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
