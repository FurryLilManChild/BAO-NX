#!/usr/bin/env python3
"""bao-nx (2026-12-17): every system-service call added since the last console-tested commit, beside the code that
already holds the same service. Run before packaging any Switch build; the result goes in PACKAGE_NOTES.txt.

Usage: python tools/bao_service_check.py <last console-tested commit> [end commit, default HEAD]

Why: test 10's first build opened three clkrst sessions for a log line while sdk/src/ui/switch_perf.cpp already held
three for the same clocks; pcv ran out of session memory (2011-0102) and the console rebooted. A new session to a
system service can take the console down, so each one needs a line in tools/service_calls_explained.txt:
  <file>|<service>|<why it is needed and why nothing existing serves>
FAIL (exit 1) while an added call has no line there.
"""
import os
import re
import subprocess
import sys

# libnx service starts and sessions: fooInitialize(, fooOpenSession(, fooOpenXxxSession(, smGetService(, serviceCreate
RE_CALL = re.compile(r'\b(sm(?:GetService\w*)|service(?:Create\w*)|([a-z][a-z0-9]{1,15})(Initialize|OpenSession|Open[A-Z]\w*Session))\s*\(')
SKIP = {'rex', 'std', 'dk', 'deko', 'plume', 'imgui', 'fmt', 'mutex', 'condvar', 'thread'}
ROOTS = ['app/src', 'sdk/src', 'sdk/include']


def service_of(m):
    return m.group(2) if m.group(2) else m.group(1)


def main():
    base = sys.argv[1]
    head = sys.argv[2] if len(sys.argv) > 2 else 'HEAD'
    os.chdir(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    diff = subprocess.run(['git', 'diff', '-U0', base, head, '--'] + ROOTS, capture_output=True, text=True,
                          encoding='utf-8', errors='replace').stdout
    added = []
    cur = None
    for line in diff.splitlines():
        if line.startswith('+++ b/'):
            cur = line[6:]
        elif line.startswith('+') and not line.startswith('+++') and cur:
            code = line[1:].split('//')[0]
            for m in RE_CALL.finditer(code):
                svc = service_of(m)
                if svc not in SKIP:
                    added.append((cur, svc, line[1:].strip()))
    explained = {}
    path = 'tools/service_calls_explained.txt'
    if os.path.exists(path):
        for line in open(path, encoding='utf-8'):
            parts = line.rstrip('\n').split('|', 2)
            if len(parts) == 3 and not line.startswith('#'):
                explained[(parts[0], parts[1])] = parts[2]
    print(f'service calls added from {base} to {head}: {len(added)}')
    fail = False
    for f, svc, text in added:
        grep = subprocess.run(['git', 'grep', '-n', '-E', rf'\b{svc}(Initialize|OpenSession|Open[A-Z]\w*Session)\s*\('] +
                              ROOTS, capture_output=True, text=True).stdout.splitlines()
        others = [g for g in grep if not g.startswith(f + ':')]
        why = explained.get((f, svc))
        print(f'\n{f}: {svc}: {text[:160]}')
        print(f'  existing holders of {svc} elsewhere: {len(others)}')
        for g in others[:12]:
            print(f'    {g[:200]}')
        if why:
            print(f'  explained: {why}')
        else:
            print('  NOT EXPLAINED: reuse an existing holder, or add a line to tools/service_calls_explained.txt')
            fail = True
    print('\nRESULT:', 'FAIL' if fail else 'PASS')
    sys.exit(1 if fail else 0)


if __name__ == '__main__':
    main()
