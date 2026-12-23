#!/usr/bin/env python3
"""bao-nx (2026-12-22): where the web installer finds each of the game's shaders in the player's own files.

    python tools/bao_shader_records.py --index out/installer_prep/index0.txt [--index ...] --dump out/renut_shader_dump
        [--dump <folder of more containers>] --out shader_records.json

Reads tools/bao_ue3_shader_index.cpp's output (every container's place in every package) and picks few packages and few
of their LZX blocks that together hold every container of the dump. Positions, sizes and hashes only: no game data.
The game's own disc comes first; a container only a DLC has is listed for every DLC that has it, so the page needs only
the DLC the player gives.

shader_records.json:
  { "count": n, "groups": [ { "dlc": null or the DLC folder's name, "shaders": n, "files": [
      { "path", "size", "runs": [ [offset, bits, [stored, size, stored, size, ...], [at, length, sha, ...]], ... ] } ] } ] }
A run is consecutive blocks of a file, decoded one by one and joined (bits: the LZX window; 0: stored as it is); each
container sits at "at" in the joined bytes, with the first 24 hex digits of its SHA-256.
"""
import argparse
import bisect
import collections
import hashlib
import heapq
import json
import os
import re
import sys
import time
from concurrent.futures import ThreadPoolExecutor

T0 = time.time()


def read_index(paths, prefix, wanted):
    """{ file under the prefix: (size, blocks [(virt, size, offset, stored, bits)], containers { name: (kind, at,
    length) }) }, the wanted containers only (the index names 2 million places: all of them would take 1 GB)."""
    names = {n: n for n in wanted}
    out = {}
    cur = None
    for p in paths:
        for line in open(p, encoding='utf-8'):
            t = line.rstrip('\n').split('\t')
            if t[0] == 'F':
                cur = (int(t[2]), [], {}) if t[1].startswith(prefix) else None
                if cur:
                    out[t[1][len(prefix):]] = cur
            elif cur is None:
                continue
            elif t[0] == 'B':
                cur[1].append((int(t[3]), int(t[4]), int(t[1]), int(t[2]), int(t[5])))
            elif t[0] in 'RC':
                n = names.get(t[3])
                if n and n not in cur[2]:
                    cur[2][n] = (t[0], int(t[1]), int(t[2]))
            elif t[0] == 'I':
                sys.exit(f'a shader inside a nested cache ({t[3]}): not written for')
    return out


def blocks_of(entry, name):
    """The indices of the blocks a container sits in; None when it cannot be read (a block that did not unpack)."""
    _, blocks, containers = entry
    kind, at, length = containers[name]
    if kind == 'R':
        return ()
    first = bisect.bisect_right(blocks, (at, 1 << 62)) - 1
    got = []
    i = first
    while i < len(blocks) and blocks[i][0] < at + length:
        if i < 0 or blocks[i][4] < 0:
            return None
        got.append(i)
        i += 1
    return tuple(got) if got and blocks[got[0]][0] <= at else None


def choose(files, wanted):
    """Greedy: the file with the most containers still wanted, again and again. [(file, [names])]"""
    left = set(wanted)
    usable = {f: {n for n in e[2] if n in left and blocks_of(e, n) is not None} for f, e in files.items()}
    heap = [(-len(s), f) for f, s in usable.items() if s]
    heapq.heapify(heap)
    picked = []
    while heap and left:
        count, f = heapq.heappop(heap)
        new = usable[f] & left
        if not new:
            continue
        if len(new) != -count:
            heapq.heappush(heap, (-len(new), f))
            continue
        picked.append((f, sorted(new)))
        left -= new
    return picked, left


def runs_of(entry, names, sha):
    _, blocks, containers = entry
    runs = []
    raw = [n for n in names if containers[n][0] == 'R']
    for n in raw:
        _, at, length = containers[n]
        runs.append([at, 0, [length, length], [0, length, sha[n]]])
    need = collections.defaultdict(list)
    for n in names:
        if containers[n][0] != 'R':
            need[blocks_of(entry, n)].append(n)
    used = sorted({i for b in need for i in b})
    groups = []
    linked = {(b[k], b[k + 1]) for b in need for k in range(len(b) - 1)}
    for i in used:  # blocks joined only where a container crosses from one into the next
        if groups and groups[-1][-1] == i - 1 and (i - 1, i) in linked:
            groups[-1].append(i)
        else:
            groups.append([i])
    where = {i: g for g, bl in enumerate(groups) for i in bl}
    holds = collections.defaultdict(list)
    for b, ns in need.items():
        holds[where[b[0]]] += ns
    for g, bl in enumerate(groups):
        off, bits, base = blocks[bl[0]][2], blocks[bl[0]][4], blocks[bl[0]][0]
        pos = off
        sizes = []
        for i in bl:
            assert blocks[i][2] == pos and blocks[i][4] == bits, 'blocks of a run not side by side'
            sizes += [blocks[i][3], blocks[i][1]]
            pos += blocks[i][3]
        cont = []
        for n in sorted(holds[g], key=lambda x: containers[x][1]):
            cont += [containers[n][1] - base, containers[n][2], sha[n]]
        runs.append([off, bits, sizes, cont])
    return runs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--index', action='append', required=True)
    ap.add_argument('--dump', action='append', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--hashes', help='keeps the containers\' hashes between runs')
    ap.add_argument('--game', default='game/disc1/')
    ap.add_argument('--dlc', default='dlc/')
    a = ap.parse_args()
    sha = json.load(open(a.hashes)) if a.hashes and os.path.exists(a.hashes) else {}
    names = {n[:-4]: d for d in a.dump for n in os.listdir(d) if re.fullmatch(r'(vs|ps)_[0-9a-f]{16}\.bin', n)}
    sha = {n: h for n, h in sha.items() if n in names}

    def hash_of(n):  # a container's name is its own hash, so a hash kept from an earlier run holds
        return n, hashlib.sha256(open(os.path.join(names[n], n + '.bin'), 'rb').read()).hexdigest()[:24]
    with ThreadPoolExecutor(8) as ex:
        sha.update(ex.map(hash_of, [n for n in names if n not in sha]))
    if a.hashes:
        json.dump(sha, open(a.hashes, 'w'))
    print(f'{len(sha)} containers hashed, {time.time() - T0:.0f} s', flush=True)
    if len(set(sha.values())) != len(sha):
        sys.exit('two containers share a hash')
    groups = []

    def group(name, files, wanted):
        picked, left = choose(files, wanted)
        if name is None:
            left_out = left
        elif left:
            sys.exit(f'{name}: {len(left)} containers cannot be read')
        else:
            left_out = set()
        fl = [{'path': f, 'size': files[f][0], 'runs': runs_of(files[f], names, sha)} for f, names in picked]
        blocks = sum(len(r[2]) // 2 for x in fl for r in x['runs'])
        decoded = sum(sum(r[2][1::2]) for x in fl for r in x['runs'])
        n = sum(len(r[3]) // 3 for x in fl for r in x['runs'])
        groups.append({'dlc': name, 'shaders': n, 'files': fl})
        print(f'{name or "the game"}: {n} shaders, {len(fl)} files, {blocks} blocks, {decoded / 1e6:.0f} MB unpacked, '
              f'{time.time() - T0:.0f} s', flush=True)
        return left_out

    left = group(None, read_index(a.index, a.game, sha), sha)
    dlc = collections.defaultdict(dict)
    for f, e in read_index(a.index, a.dlc, left).items():
        pack, _, path = f.partition('/')
        dlc[pack][path] = e
    found = set()
    for pack in sorted(dlc):
        has = {n for e in dlc[pack].values() for n in e[2]} & left
        if has:
            group(pack, dlc[pack], has)
            found |= has
    if left - found:
        sys.exit(f'{len(left - found)} shaders of the dump are in no file: {sorted(left - found)[:8]}')
    with open(a.out, 'w', encoding='utf-8', newline='\n') as f:
        json.dump({'count': len(sha), 'groups': groups}, f, separators=(',', ':'))
        f.write('\n')
    print(f'{len(sha)} shaders; {a.out}: {os.path.getsize(a.out):,} bytes')


if __name__ == '__main__':
    main()
