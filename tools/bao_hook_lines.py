#!/usr/bin/env python3
"""bao-nx (2026-12-15): the bound Renut hook lines of a hooks folder, as `file line macro address handler name`, the name
being the leading D3D name of the line's comment (Katamari's form) or the name a `Katamari sub_X` note maps to.

  python tools/bao_hook_lines.py HOOKDIR [--katamari-names BASE_HOOKDIR]
"""
import argparse
import glob
import os
import re

LINE = re.compile(r'^(BANJO_RENUT_HOOK(?:_RAW)?(?:_SHARED)?)\((sub_[0-9A-F]{8})(?:,\s*([^)]*))?\)')
NAME = re.compile(r'//\s*((?:D3D|XG|Direct3D)[A-Za-z0-9_]+)')
KAT = re.compile(r'Katamari sub_([0-9A-F]{8})')


def lines(hookdir):
    out = []
    for path in sorted(glob.glob(os.path.join(hookdir, '*.cpp'))):
        prev = ''
        for i, text in enumerate(open(path, encoding='utf-8', errors='replace'), 1):
            m = LINE.match(text.strip())
            if m:
                comment = text.split('//', 1)[1] if '//' in text else ''
                names = NAME.findall('//' + comment)
                kat = KAT.findall(comment)
                out.append(dict(file=os.path.basename(path), line=i, macro=m.group(1), addr=m.group(2)[4:],
                                handler=(m.group(3) or '').strip(), names=names, kat=kat, prev=prev.strip()))
            prev = text
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('hookdir')
    ap.add_argument('--katamari-names', default='')
    a = ap.parse_args()
    kat_name = {}
    if a.katamari_names:
        for e in lines(a.katamari_names):
            if e['names']:
                kat_name[e['addr']] = e['names'][0]
    for e in lines(a.hookdir):
        name = ''
        for k in e['kat']:
            if k in kat_name:
                name = kat_name[k]
                break
        if not name and e['names']:
            name = e['names'][0]
        print(e['file'], e['line'], e['macro'], e['addr'], e['handler'] or '-', name or '?')


if __name__ == '__main__':
    main()
