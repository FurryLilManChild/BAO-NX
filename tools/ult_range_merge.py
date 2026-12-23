#!/usr/bin/env python3
"""One three-way merge per file over a whole base range (bao-nx, 2026-12-18).

The base's tools/ult_port_sync.py merges commit by commit; when one file conflicts in several commits, later merges run
over the earlier commits' markers. This takes the same range in one step: for each file the range touches, ours = the
port's file, ancestor = the base at A, theirs = the base at B. Every commit in A..B comes in, as with the tool. The skip
and hand lists are the base tool's own (imported from <BASE_DIR>/tools/ult_port_sync.py).

    python tools/ult_range_merge.py --base <BASE_DIR> --range A..B [--port .] [--dry-run]

Writes out/ult_range_merge.txt. Conflicts get diff3 markers (ours / base A / base B).
"""
import argparse
import importlib.util
import os
import subprocess
import tempfile


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--base', required=True)
    ap.add_argument('--port', default='.')
    ap.add_argument('--range', required=True)
    ap.add_argument('--dry-run', action='store_true')
    a = ap.parse_args()
    spec = importlib.util.spec_from_file_location('ups', os.path.join(a.base, 'tools', 'ult_port_sync.py'))
    ups = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ups)
    A, B = a.range.split('..')
    out = subprocess.run(['git', '-C', a.base, 'diff', '--name-status', '-M', A, B], capture_output=True, text=True).stdout
    log, totals = [], {'clean': 0, 'conflict': 0, 'copied': 0, 'same': 0, 'hand': 0, 'skipped': 0, 'deleted_same': 0}
    for line in out.splitlines():
        p = line.split('\t')
        st = p[0][0]
        old, path = (p[1], p[2]) if st == 'R' else (p[1], p[1])
        if path.startswith(ups.SKIP_PREFIX):
            totals['skipped'] += 1
            log.append('SKIP %s' % path)
            continue
        dst = os.path.join(a.port, path)
        if st == 'R':
            totals['hand'] += 1
            log.append('HAND (renamed %s -> %s)' % (old, path))
            continue
        if path.startswith(ups.DEFAULT_HAND):
            totals['hand'] += 1
            log.append('HAND (the port keeps its own form) %s' % path)
            continue
        if st == 'D':
            anc = ups.git_show(a.base, A, path)
            if os.path.exists(dst) and anc is not None and open(dst, 'rb').read().replace(b'\r\n', b'\n') == anc.replace(b'\r\n', b'\n'):
                totals['deleted_same'] += 1
                log.append('DELETE (unchanged in the port) %s' % path)
                if not a.dry_run:
                    os.remove(dst)
            else:
                totals['hand'] += 1
                log.append('HAND (deleted in the base, %s) %s' % ('changed in the port' if os.path.exists(dst) else 'not in the port', path))
            continue
        theirs = ups.git_show(a.base, B, path)
        anc = ups.git_show(a.base, A, path) if st != 'A' else None
        if not os.path.exists(dst):
            if st == 'A':
                totals['copied'] += 1
                log.append('COPY %s' % path)
                if not a.dry_run:
                    os.makedirs(os.path.dirname(dst) or '.', exist_ok=True)
                    open(dst, 'wb').write(theirs)
            else:
                totals['hand'] += 1
                log.append('HAND (not in the port under this path) %s' % path)
            continue
        ours = open(dst, 'rb').read()
        crlf = b'\r\n' in ours
        o, t = ours.replace(b'\r\n', b'\n'), theirs.replace(b'\r\n', b'\n')
        an = anc.replace(b'\r\n', b'\n') if anc is not None else b''
        if o == t:
            totals['same'] += 1
            continue
        if o == an:
            merged, conflicts = t, 0
        else:
            with tempfile.TemporaryDirectory() as td:
                fs = []
                for n, d in (('o', o), ('a', an), ('t', t)):
                    f = os.path.join(td, n)
                    open(f, 'wb').write(d)
                    fs.append(f)
                r = subprocess.run(['git', 'merge-file', '-p', '--diff3', '-L', 'ours', '-L', 'base ' + A, '-L', 'base ' + B] + fs,
                                   capture_output=True)
                merged, conflicts = r.stdout, r.returncode
        if conflicts < 0:
            totals['hand'] += 1
            log.append('HAND (merge-file failed) %s' % path)
            continue
        if conflicts:
            totals['conflict'] += 1
            log.append('CONFLICT x%d %s' % (conflicts, path))
        else:
            totals['clean'] += 1
            log.append('MERGED %s' % path)
        if not a.dry_run:
            if crlf:
                merged = merged.replace(b'\n', b'\r\n')
            open(dst, 'wb').write(merged)
    os.makedirs(os.path.join(a.port, 'out'), exist_ok=True)
    open(os.path.join(a.port, 'out', 'ult_range_merge.txt'), 'w').write('\n'.join(log) + '\n%r\n' % totals)
    print(totals)


if __name__ == '__main__':
    main()
