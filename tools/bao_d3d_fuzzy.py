#!/usr/bin/env python3
"""bao-nx (2026-12-15): places the Renut hooks that tools/xdk_sigmatch.py's exact find left out, from a reference port
whose hooks are bound (S4ep2-XBLA-nx, XDK 2.0.20871, D3D9LTCG) onto this game (XDK 2.0.21250).

The XDK links Direct3D in the same order in every game, so a function the exact signature missed sits between the
counterparts of its nearest found neighbours. In that window every function is scored against the reference function by
difflib's ratio over its opcode sequence (primary and extended opcode of each word: register allocation and immediates
left out), and the best few are printed with their size. A lead, read by hand before it is bound.

  python tools/bao_d3d_fuzzy.py REF_GEN REF_IMAGE REF_TABLE.json FIND_OUTPUT GEN IMAGE [--top 4] [--names a,b]
"""
import argparse
import bisect
import difflib
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from xdk_sigmatch import sizes  # noqa: E402

BASE = 0x82000000


def word(img, addr):
    o = addr - BASE
    return struct.unpack('>I', img[o:o + 4])[0]


def tokens(img, addr, n):
    out = []
    for i in range(n):
        w = word(img, addr + 4 * i)
        op = w >> 26
        if op in (19, 31, 59, 63):
            out.append(op * 2048 + ((w >> 1) & 0x3FF))
        elif op == 4:
            out.append(op * 2048 + (w & 0x7FF))
        else:
            out.append(op)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('ref_gen')
    ap.add_argument('ref_image')
    ap.add_argument('ref_table')
    ap.add_argument('find_output')
    ap.add_argument('gen')
    ap.add_argument('image')
    ap.add_argument('--top', type=int, default=4)
    ap.add_argument('--names', default='')
    ap.add_argument('--window', type=int, default=400, help='most functions searched on each side when unbounded')
    a = ap.parse_args()
    ref_img = open(a.ref_image, 'rb').read()
    img = open(a.image, 'rb').read()
    ref_sizes = sizes(a.ref_gen)
    our_sizes = sizes(a.gen)
    ours = sorted(our_sizes)
    table = json.load(open(a.ref_table))
    ref_of = {name: int(e['address'], 16) for name, e in table.items()}
    found = {}
    missing = []
    for line in open(a.find_output):
        parts = line.split()
        if len(parts) >= 2 and parts[0] in ref_of:
            if parts[1] == 'not':
                missing.append(parts[0])
            elif len(parts) == 2:
                found[parts[0]] = int(parts[1], 16)
            else:
                missing.append(parts[0])
    if a.names:
        missing = [n for n in a.names.split(',')]
    anchors = sorted((ref_of[n], found[n]) for n in found)
    ref_keys = [r for r, _ in anchors]
    for name in missing:
        ra = ref_of.get(name)
        if ra is None or ra not in ref_sizes:
            print(f'{name}: no reference size')
            continue
        rn = ref_sizes[ra]
        rt = tokens(ref_img, ra, rn)
        i = bisect.bisect_left(ref_keys, ra)
        lo = anchors[i - 1][1] if i > 0 else None
        hi = anchors[i][1] if i < len(anchors) else None
        if lo is not None and hi is not None and lo < hi:
            cands = [f for f in ours if lo < f < hi]
            how = f'between {lo:08X} and {hi:08X}'
        else:
            centre = lo if lo is not None else hi
            j = bisect.bisect_left(ours, centre)
            cands = ours[max(0, j - a.window): j + a.window]
            how = f'around {centre:08X} (unbounded)'
        scored = []
        for f in cands:
            n = our_sizes[f]
            if n < rn * 0.5 or n > rn * 2 + 8:
                continue
            sm = difflib.SequenceMatcher(None, rt, tokens(img, f, n), autojunk=False)
            scored.append((sm.ratio(), f, n))
        scored.sort(reverse=True)
        best = ', '.join(f'{f:08X} {r:.2f} ({n})' for r, f, n in scored[:a.top])
        print(f'{name}: ref {ra:08X} ({rn}); {len(cands)} in window {how}: {best}')


if __name__ == '__main__':
    main()
