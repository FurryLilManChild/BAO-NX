#!/usr/bin/env python3
"""Unpack a frame capture's capture.pack (render/draw.cpp's capture writer, 2026-12-21) into its files.

  capture_unpack.py <capture folder or captures folder>

Each entry is "BCP1", u32 name length, u64 data length (little-endian), the name, the data. Files already there
are left alone. A short last entry (the game stopped mid-write) is reported and skipped.
"""
import os
import struct
import sys


def unpack(folder):
    pack = os.path.join(folder, 'capture.pack')
    if not os.path.isfile(pack):
        return 0
    n = 0
    with open(pack, 'rb') as f:
        while True:
            head = f.read(16)
            if not head:
                break
            if len(head) < 16 or head[:4] != b'BCP1':
                print(f'{pack}: bad entry at {f.tell() - len(head)}, stopped')
                break
            name_len, data_len = struct.unpack('<IQ', head[4:])
            name = f.read(name_len).decode('utf-8', 'replace')
            data = f.read(data_len)
            if len(data) < data_len or '/' in name or '\\' in name or name in ('', '.', '..'):
                print(f'{pack}: entry {name!r} short or bad, stopped')
                break
            out = os.path.join(folder, name)
            if not os.path.exists(out):
                with open(out, 'wb') as o:
                    o.write(data)
            n += 1
    print(f'{folder}: {n} files from capture.pack')
    return n


def unpack_any(path):
    if os.path.isfile(os.path.join(path, 'capture.pack')):
        return unpack(path)
    total = 0
    for d in sorted(os.listdir(path)):
        sub = os.path.join(path, d)
        if os.path.isdir(sub):
            total += unpack(sub)
    return total


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    unpack_any(sys.argv[1])
