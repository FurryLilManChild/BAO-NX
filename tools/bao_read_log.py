#!/usr/bin/env python3
"""bao-nx (2026-12-17): one timeline of a console run, read before anything else is said about it.

Usage: python tools/bao_read_log.py <logs folder> [renut_NNN.log]
  (with no log named: the newest renut_*.log of the folder; rex/rex_profile.log beside it gives the clocks of builds
  before the [clocks] line)

Why: test 9's first reading missed the 19 s at 720 (searched by the most common lines) and the clocks (in
rex/rex_profile.log, not the main log). This prints every 10 s window in order with its fps, render thread and GPU time,
the main pass's size, time and draws, and the clocks; then every event between them: port menu writes (with keys and
values from 2026-12-17's build), resolution changes, captures, freezes, warnings of crashes.
"""
import datetime as dt
import glob
import os
import re
import sys

RE_TIME = re.compile(r'^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)\.\d+\]')
RE_PERIOD = re.compile(r'\[renut\] [0-9.]+ s: (\d+) game frames \(([0-9.]+) fps\), render thread busy ([0-9.]+) ms a '
                       r'frame .*?GPU ([0-9.]+) ms a frame.*?; (\d+) draws')
RE_GPU = re.compile(r'GPU profile: ([0-9.]+) ms per frame over (\d+) frames')
RE_MAIN = re.compile(r'^\s+([0-9.]+) ms  draws (\d+)x(\d+) color\+depth  \(([0-9.]+) draws a frame\)')
RE_CLOCKS = re.compile(r'\[clocks\] (CPU [0-9.]+ MHz, GPU [0-9.]+ MHz.*)$')
RE_PROF_WIN = re.compile(r'^==== ([0-9.]+) s \|')
RE_PROF_CLK = re.compile(r'clocks: CPU ([0-9.]+) MHz, GPU ([0-9.]+) MHz, memory ([0-9.]+) MHz')
EVENTS = [
    (re.compile(r'game menu: \d+ setting\(s\) written.*'), 'menu'),
    (re.compile(r'Render resolution .*'), 'resolution'),
    (re.compile(r'frame capture \d+.*|capture.*written.*', re.I), 'capture'),
    (re.compile(r'\[clocks\] port menu.*|\[clocks\] (?!CPU).*'), 'clocks'),
    (re.compile(r'stall|freeze|hitch', re.I), None),
    (re.compile(r'\[critical\].*|crash.*', re.I), 'CRASH?'),
    (re.compile(r'DLC: .*'), 'dlc'),
    (re.compile(r'occlusion GPU time: .*|occlusion queries: real answers .*|always_compare: .*|marked compare is off.*'), 'renderer'),
    (re.compile(r'switch build \S+'), 'build'),
]


def main():
    folder = sys.argv[1]
    if len(sys.argv) > 2:
        log = sys.argv[2] if os.path.isabs(sys.argv[2]) else os.path.join(folder, sys.argv[2])
    else:
        logs = sorted(glob.glob(os.path.join(folder, 'renut_*.log')), key=os.path.getmtime)
        log = logs[-1]
    print(f'log: {log}')
    start = None
    rows = []   # (time, kind, text)
    cur_gpu = None
    for line in open(log, encoding='utf-8', errors='replace'):
        m = RE_TIME.match(line)
        if m:
            t = dt.datetime.strptime(m.group(1), '%Y-%m-%d %H:%M:%S')
            start = start or t
            now = t
        elif start is None:
            continue
        p = RE_PERIOD.search(line)
        if p:
            rows.append((now, 'window', f'{float(p.group(2)):6.2f} fps  rt {float(p.group(3)):5.2f} ms  '
                                         f'gpu {float(p.group(4)):6.2f} ms  {int(p.group(5)) // 10:6d} draws/s'))
            continue
        g = RE_GPU.search(line)
        if g:
            cur_gpu = now
            continue
        mm = RE_MAIN.match(line)
        if mm and cur_gpu and float(mm.group(4)) >= 1.0:
            rows.append((cur_gpu, 'main', f'{mm.group(2)}x{mm.group(3)} main pass {float(mm.group(1)):6.2f} ms, '
                                          f'{float(mm.group(4)):5.1f} draws a frame'))
            continue
        c = RE_CLOCKS.search(line)
        if c:
            rows.append((now, 'clocks', c.group(1)))
            continue
        for rx, kind in EVENTS:
            e = rx.search(line)
            if e and kind:
                rows.append((now, kind, e.group(0)[:220]))
                break
    # Clocks of builds before the [clocks] line: rex/rex_profile.log's windows (seconds from the start).
    if not any(k == 'clocks' and r.startswith('CPU') for _, k, r in rows):
        prof = os.path.join(folder, 'rex', 'rex_profile.log')
        if os.path.exists(prof) and start:
            secs = None
            last = None
            for line in open(prof, encoding='utf-8', errors='replace'):
                w = RE_PROF_WIN.match(line)
                if w:  # a window's header gives its length: the time since start is their sum
                    secs = (secs or 0.0) + float(w.group(1))
                c = RE_PROF_CLK.search(line)
                if c and secs is not None:
                    val = f'CPU {c.group(1)} MHz, GPU {c.group(2)} MHz, memory {c.group(3)} MHz (rex_profile.log)'
                    if val != last:
                        rows.append((start + dt.timedelta(seconds=secs), 'clocks', val))
                        last = val
            print('clocks: from rex/rex_profile.log (its windows summed from the start, so +-10 s; check that '
                  'its build line matches the log\'s)')
    rows.sort(key=lambda r: r[0])
    for t, kind, text in rows:
        print(f'{t:%H:%M:%S}  {kind:10s} {text}')


if __name__ == '__main__':
    main()
