#!/usr/bin/env python3
"""bao-nx (2026-12-21): the shaders the console saved because the package lacked them, checked against the package's set.

    python tools/bao_shader_capture_check.py <the SD card's shader_capture folder> [<more folders>...]

The console writes every shader it meets without a host shader to sdmc:/switch/bao-nx/shader_capture (Renut's
renut_shader_capture_dir), and draws nothing with it. Test 14's black Deathstroke and Bruce Wayne were 388 such pixel
shaders, saved by the console since test 5 and never added to out/renut_shader_dump, the set the package is built from.
Run this at every packaging with the latest copy of that folder: it prints each missing shader and ends with
RESULT: PASS (none missing) or RESULT: FAIL (add them: docs/bao-notes.md "Shaders").
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DUMP = os.path.join(ROOT, 'out', 'renut_shader_dump')
GLSL = os.path.join(ROOT, 'out', 'deko3d_shaders', 'glsl_opt')
TABLE = os.path.join(ROOT, 'app', 'out', 'renut_switch_release', 'shader_cache_switch.cpp')


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    saved = set()
    for folder in sys.argv[1:]:
        saved |= {f.lower() for f in os.listdir(folder) if re.fullmatch(r'(vs|ps)_[0-9a-fA-F]{16}\.bin', f)}
    dump = {f.lower() for f in os.listdir(DUMP)}
    glsl = {f.lower()[:-5] + '.bin' for f in os.listdir(GLSL) if f.lower().endswith('.glsl')}
    table = {int(h, 16) for h in re.findall(r'^\t\{ (0x[0-9A-F]+),', open(TABLE, encoding='utf-8').read(), re.M)}
    missing = []
    for name in sorted(saved):
        where = [w for w, ok in (('dump', name in dump), ('glsl', name in glsl), ('table', int(name[3:19], 16) in table))
                 if not ok]
        if where:
            missing.append(name)
            print(f'missing {name}: not in {", ".join(where)}')
    print(f'{len(saved)} saved by the console, {len(missing)} missing from the package set')
    print('RESULT:', 'PASS' if not missing else 'FAIL')
    sys.exit(1 if missing else 0)


if __name__ == '__main__':
    main()
