#!/usr/bin/env python3
"""bao-nx (2026-12-23): keep the line numbers a PGO profile was recorded with.

GCC finds a function's counts by its name and its line (tools/pgo_profile_check.py): lines added above a function drop its
counts, and the build says nothing. Test 21's first build lost 98 functions of plume_deko3d.cpp and 56 of pipeline.cpp to
about forty added lines. This puts a "#line N" after every hunk that adds or removes lines since the recorded commit, N the
number the next line had there. Run again after further edits (its own old lines are taken out first); after a new
recording session, take them out with --remove.

    python tools/pgo_keep_lines.py RECORDED_COMMIT FILE ...        python tools/pgo_keep_lines.py --remove FILE ...
A hunk that ends inside a macro call or a string needs a look by hand: the compile fails there."""
import difflib
import subprocess
import sys

MARK = b'  // PGO: the recorded line (tools/pgo_keep_lines.py)'


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    for path in sys.argv[2:]:
        raw = open(path, 'rb').read()
        nl = b'\r\n' if b'\r\n' in raw else b'\n'
        new = [x for x in raw.replace(b'\r\n', b'\n').split(b'\n') if not x.endswith(MARK)]
        out, marks = [], 0
        if sys.argv[1] == '--remove':
            out = new
        else:
            old = subprocess.run(['git', 'show', '%s:%s' % (sys.argv[1], path.replace('\\', '/'))], capture_output=True,
                                 check=True).stdout.replace(b'\r\n', b'\n').split(b'\n')
            shift = 0
            for tag, i1, i2, j1, j2 in difflib.SequenceMatcher(None, old, new, autojunk=False).get_opcodes():
                if tag == 'equal' and i1 - j1 != shift:
                    out.append(b'#line %d' % (i1 + 1) + MARK)
                    marks += 1
                    shift = i1 - j1
                out += new[j1:j2]
        open(path, 'wb').write(nl.join(out))
        print('%s: %d #line' % (path, marks))


if __name__ == '__main__':
    main()
