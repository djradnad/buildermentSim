"""Branching / restart A/B for bmown (RESEARCH 18.AH): build bmb from this commit's ownsolver/bmown.cpp with
mk_bmb.py (a copy of the research generator; branching only, every proof rule unchanged), then run every case of a
list with the same options.

    python3 tools/longrun/bmb/run.py CASES TIMEOUT [bmb options...]

CASES is a text file with one spec path per line (relative to the repo root, or to ownsolver/tests as in
ownsolver/tests/race_set.txt). Per case it prints the whole bmb output between "=== CASE" and "=== END", then one
summary line:
    CASE spec | options | STATUS s | CONFLICTS c | TIME t | EXACT ok/FAIL/-
EXACT is the exact flow check (ownsolver/tests/common.exact_check) of a FOUND grid; "-" for any other status.
bmb ignores options it does not know, so the options are checked against the generated source first: an unknown
option, a missing value, --timeout (set here) or a --score other than chb, mix or impact stops the run with
"BADOPT ..." and exit code 2 before any case runs.
"""
import json
import os
import re
import subprocess
import sys
import time

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
sys.path[:0] = [os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), R]
from common import from_json, parse_grid, exact_check  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(R, 'bmb_build')


def build():
    os.makedirs(BUILD, exist_ok=True)
    src, exe = os.path.join(BUILD, 'bmb.cpp'), os.path.join(BUILD, 'bmb')
    subprocess.run([sys.executable, '-I', os.path.join(HERE, 'mk_bmb.py'), os.path.join(R, 'ownsolver', 'bmown.cpp'), src],
                   check=True)
    subprocess.run(['g++', '-O2', '-std=c++17', '-frounding-math', '-ffp-contract=off', '-I', os.path.join(R, 'ownsolver'),
                    '-o', exe, src], check=True)
    return exe, src


def check_opts(src, opts):
    """an error text for options bmb would not read as meant, else None"""
    known = {}                       # option -> values it takes (an option also matched elsewhere keeps the most)
    for m in re.finditer(r'a == "(--[\w-]+)"(?: && i \+ (\d) < argc)?', open(src).read()):
        known[m.group(1)] = max(known.get(m.group(1), 0), int(m.group(2) or 0))
    i = 0
    while i < len(opts):
        a = opts[i]
        if a == '--timeout':
            return '--timeout is set by run.py'
        if a not in known:
            return 'unknown option %s' % a
        n = known[a]
        if i + n >= len(opts):
            return '%s needs %d value(s)' % (a, n)
        vals = opts[i + 1:i + 1 + n]
        if any(v.startswith('--') for v in vals):
            return '%s needs %d value(s)' % (a, n)
        if a == '--score' and vals[0] not in ('chb', 'mix', 'impact'):
            return '--score %s is not chb, mix or impact' % vals[0]
        i += 1 + n
    return None


def spec_path(line):
    for base in (R, os.path.join(R, 'ownsolver', 'tests')):
        p = os.path.join(base, line)
        if os.path.exists(p):
            return p
    raise FileNotFoundError(line)


def check(path, lines):
    win = from_json(json.load(open(path)))
    grid = '\n'.join(lines[1:1 + win.H])
    opts = [int(t) for t in lines[1 + win.H].split()[1:]]
    for grp, j in zip(win.port_options, opts):
        win.ports.update(grp[j])
    win.port_options = []
    ok, why = exact_check(win, parse_grid(grid))
    return 'ok' if ok else 'FAIL ' + str(why)


def main(argv):
    cases, timeout, opts = argv[0], argv[1], argv[2:]
    exe, src = build()
    bad = check_opts(src, opts)
    if bad:
        print('BADOPT %s | %s' % (bad, ' '.join(opts)), flush=True)
        sys.exit(2)
    for line in open(os.path.join(R, cases)):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        path = spec_path(line)
        t0 = time.time()
        p = subprocess.run([exe, path, '--timeout', timeout, *opts], capture_output=True, text=True)
        wall = time.time() - t0
        out = p.stdout
        print('=== CASE %s | %s' % (line, ' '.join(opts)))
        print(out.rstrip())
        print('=== END exit %d wall %.3f' % (p.returncode, wall))
        lines = out.strip().split('\n')
        status = lines[0].split()[1] if lines and lines[0].startswith('STATUS') else 'ERROR'
        conf = next((l.split()[2] for l in lines if l.startswith('CDCL conflicts')), '-')
        tm = next((l.split()[1] for l in lines if l.startswith('TIME ')), '-')
        exact = check(path, lines) if status == 'FOUND' else '-'
        print('CASE %s | %s | STATUS %s | CONFLICTS %s | TIME %s | EXACT %s' % (line, ' '.join(opts), status, conf, tm, exact),
              flush=True)


if __name__ == '__main__':
    main(sys.argv[1:])
