"""FIND-only runs on the contiguous placements of one N:N box (classes as in place.py). Per class, in parallel for up
to TIMEOUT s: bmown with --vnoise s for each seed (real flows), and optionally CP-SAT (cpsat.py) at flow lattice D.
The first exact-checked FOUND wins and stops the rest. Nothing here is a proof: an INFEASIBLE from CP-SAT holds only on
its lattice, and the job is not audited as a proof run, so every non-FOUND result is reported as "no find".
  find.py n:W:H TIMEOUT [--classes a,b;a,b...] [--seeds 1,2,3] [--cpsat D] [-- bmown args]
One line per class: n W H a b FOUND|NOFIND engine time exact_check gsim1 PASS|FAIL [grid rows], then each engine's last
status (gsim1: common.gsim_one, each input alone, then all fed);
then SUMMARY n W H classes C done D FOUND f NOFIND m."""
import json, os, subprocess, sys, tempfile, time
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import balancer_window, to_json, from_json, parse_grid, exact_check, gsim_one

argv = sys.argv[1:]
extra = argv[argv.index('--') + 1:] if '--' in argv else []
argv = argv[:argv.index('--')] if '--' in argv else argv
n, W, H = map(int, argv[0].split(':'))
timeout = int(argv[1])
classes, seeds, D = None, [1, 2, 3], None
for i, a in enumerate(argv):
    if a == '--classes':
        classes = [tuple(map(int, c.split(','))) for c in argv[i + 1].split(';')]
    if a == '--seeds':
        seeds = [int(s) for s in argv[i + 1].split(',') if s]
    if a == '--cpsat':
        D = int(argv[i + 1])
k = H - n
todo = classes or [(a, b) for a in range(k + 1) for b in range(k + 1) if (k - a, k - b) >= (a, b)]


def lattice(js, D):
    """The same window with flows in whole 1/D units: each input carries D of its own item, each output D/n of each."""
    assert D % n == 0, 'D must be a multiple of n'
    js = dict(js, D=D, ports=[p[:4] + [[D if v else 0 for v in p[4]] if p[3] == 'in' else [D // n] * n]
                              for p in js['ports']])
    return js


def write(js):
    f = tempfile.NamedTemporaryFile('w', suffix='.json', delete=False)
    json.dump(js, f)
    f.close()
    return f.name


nfound = 0
for a, b in todo:
    js = to_json(balancer_window(n, n, W, H, list(range(a, a + n)), list(range(b, b + n))))
    spec = write(js)
    win = from_json(js)
    runs = {f'own{s}': [os.path.join(ROOT, 'ownsolver', 'bmown'), spec, '--timeout', str(timeout), '--vnoise', str(s)] + extra
            for s in seeds}
    tmp = [spec]
    if D:
        tmp.append(write(lattice(js, D)))
        runs[f'cpsat{D}'] = [sys.executable, os.path.join(ROOT, 'tools', 'longrun', 'cpsat.py'), tmp[-1], str(timeout)]
    t0 = time.time()
    outs = {e: tempfile.NamedTemporaryFile('w+', suffix='.out', delete=False) for e in runs}  # no pipe to fill
    procs = {e: subprocess.Popen(c, stdout=outs[e], stderr=subprocess.DEVNULL, text=True) for e, c in runs.items()}
    last, found = {}, None
    try:
        while procs and not found:
            for e, p in list(procs.items()):
                if p.poll() is None:
                    continue
                del procs[e]
                outs[e].seek(0)
                lines = outs[e].read().splitlines()
                if e.startswith('own'):
                    st = lines[0].split()[1] if lines and lines[0].startswith('STATUS') else '?'
                    rows = lines[1:1 + H] if st == 'FOUND' else None
                else:
                    st = next((l.split()[0] for l in lines if ' conflicts ' in l), '?')
                    rows = lines[lines.index('GRID') + 1:lines.index('GRID') + 1 + H] if 'GRID' in lines else None
                last[e] = st
                if rows:
                    ok, why = exact_check(win, parse_grid('\n'.join(rows)))
                    last[e] += ' exact_check ' + ('ok' if ok else 'FAIL ' + why)
                    if ok:
                        found = (e, time.time() - t0, rows)
                        break
            time.sleep(0.5)
    finally:
        for p in procs.values():
            p.kill()
            p.wait()
        for f in tmp + [o.name for o in outs.values()]:
            os.unlink(f)
    for e in runs:
        last.setdefault(e, 'stopped')
    engines = ' '.join(f'{e}:{s.replace(" ", "_")}' for e, s in last.items())
    nfound += bool(found)
    if found:
        g1 = gsim_one(win, {p: c for p, c in parse_grid('\n'.join(found[2])).items() if c})
        print(n, W, H, a, b, 'FOUND', found[0], '%.1f' % found[1], 'exact_check ok', 'gsim1', 'PASS' if g1[0] else 'FAIL ' + g1[1].replace(' ', '_'),
              '/'.join(found[2]), '|', engines,
              flush=True)
    else:
        print(n, W, H, a, b, 'NOFIND', '-', '%.1f' % (time.time() - t0), '-', '|', engines, flush=True)
print('SUMMARY', n, W, H, 'classes', len(todo), 'done', len(todo), 'FOUND', nfound, 'NOFIND', len(todo) - nfound, flush=True)
