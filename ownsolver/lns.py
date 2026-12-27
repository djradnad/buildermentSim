"""Band LNS with bmown as the engine: shrink a valid layout one column (or row) at a time.

  python3 ownsolver/lns.py SPEC.json SEED.txt [--timeout 30] [--bands 4,6,8] [--axes 0] [--budget S] [--out FILE]
                           [--engine own|cpsat_np] [--seeds K] [--drop K] [--cols C,C,...] [--storage]

SPEC gives the ports, flow unit and size of the seed's box; SEED holds the layout (one row per line, 2 chars per
tile, '..' empty) and must pass the exact check. A step deletes line c, keeps every tile outside a band of b lines
around it fixed (pieces no input reaches stay free: bmown wants every piece to carry flow) and lets bmown re-solve
the band in the box one line smaller (ports past c move in by one). Every find is re-checked exactly before it is
kept; the smallest layout so far is printed and appended to --out as JSON. --engine cpsat_np solves the bands with
CP-SAT on model.py instead (1 worker, as in race.py), for an A/B of the engines under the same driver. --seeds K
runs K bmown processes per band with different decision-order seeds and takes the first answer (run.portfolio).
--drop K deletes K adjacent lines c..c+K-1 per step (the box shrinks by K); --cols limits the seams c tried, so a
sweep can be split over several runners; --storage lets bmown place storage (T) in the band (own engine only)."""
import argparse
import json
import os
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'tests'))
from common import Window, from_json, parse_grid, exact_check, reachable, grid_text  # noqa: E402
from run import run, win_json  # noqa: E402


def drop(grid, axis, c, k=1):
    """the layout with lines c..c+k-1 removed (lines past them move in by k)"""
    out = {}
    for p, v in grid.items():
        if c <= p[axis] < c + k:
            continue
        q = list(p)
        if p[axis] >= c + k:
            q[axis] -= k
        out[tuple(q)] = v
    return out


def smaller(win, axis, c, k=1):
    """the window k lines smaller across axis, ports past lines c..c+k-1 moved in by k"""
    W, H = (win.W - k, win.H) if axis == 0 else (win.W, win.H - k)
    w2 = Window(W, H, win.ncom, win.D)
    for (p, d), port in win.ports.items():
        if c <= p[axis] < c + k:
            return None                             # a port on a deleted line
        q = list(p)
        if p[axis] >= c + k:
            q[axis] -= k
        w2.ports[(tuple(q), d)] = port
    w2.name = win.name
    return w2


EXTRA = ()                                          # extra bmown options (--storage)


def solve(win, timeout, engine, seeds=1):
    """the band's grid text from the engine, or None"""
    if engine == 'own':
        r = run(win, timeout, extra=EXTRA, seeds=seeds)
        return r.get('grid')
    from race import run_cpsat_np
    with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
        json.dump(win_json(win), f)
    try:
        r = run_cpsat_np(f.name, timeout)
    finally:
        os.unlink(f.name)
    return '\n'.join(r['grid']) if 'grid' in r else None


def tunnels(grid, axis, c, b):
    """underground pieces and splitters in the band attempt() frees around seam c"""
    lo = c - b // 2
    return sum(1 for p, v in grid.items() if v and v[0] in 'IOS' and lo <= p[axis] < lo + b)


def attempt(win, grid, axis, c, b, timeout, engine, seeds=1, k=1):
    w2 = smaller(win, axis, c, k)
    if w2 is None:
        return None
    g2 = drop(grid, axis, c, k)
    live = reachable(w2, g2)
    lo = c - b // 2
    w2.fixed = {(x, y): live.get((x, y)) for x in range(w2.W) for y in range(w2.H)
                if not lo <= (x, y)[axis] < lo + b and (x, y) not in g2.keys() - live.keys()}
    text = solve(w2, timeout, engine, seeds)
    if text is None:
        return None
    w2.fixed = {}                                               # a valid design of the smaller box is all we need
    g = reachable(w2, {p: v for p, v in parse_grid(text).items() if v})      # CP-SAT may leave stray pieces
    ok, why = exact_check(w2, g)
    if not ok:
        raise RuntimeError('%s find fails the exact check: %s' % (engine, why))
    return w2, g


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('spec')
    ap.add_argument('seed')
    ap.add_argument('--timeout', type=float, default=30)
    ap.add_argument('--bands', default='4,6,8')
    ap.add_argument('--axes', default='0')
    ap.add_argument('--budget', type=float, default=3600)
    ap.add_argument('--out', default='')
    ap.add_argument('--engine', default='own', choices=['own', 'cpsat_np'])
    ap.add_argument('--seeds', type=int, default=1)
    ap.add_argument('--drop', type=int, default=1)
    ap.add_argument('--cols', default='')
    ap.add_argument('--storage', action='store_true', help='bmown may place storage (T); --engine own only')
    ap.add_argument('--order', default='', choices=['', 'tunnels'],
                    help='tunnels: try seams whose band holds the most I/O/S pieces first (a try-order heuristic)')
    a = ap.parse_args()
    if a.storage:
        if a.engine != 'own':
            ap.error('--storage needs --engine own (the CP-SAT band model has no storage piece)')
        global EXTRA
        EXTRA = ('--storage',)
    win = from_json(json.load(open(a.spec)))
    win.fixed = {}
    grid = {p: v for p, v in parse_grid(open(a.seed).read().strip()).items() if v}
    ok, why = exact_check(win, grid)
    if not ok:
        sys.exit('seed fails the exact check: %s' % why)
    grid = reachable(win, grid)
    t0, start, improved = time.time(), {}, True
    while improved and time.time() - t0 < a.budget:
        improved = False
        for axis in map(int, a.axes.split(',')):
            for b in map(int, a.bands.split(',')):
                n = win.W if axis == 0 else win.H
                k = start.get((axis, b), 1)
                cs = [x for x in range(k, n - a.drop)] + [x for x in range(1, min(k, n - a.drop))]
                if a.cols:
                    cs = [x for x in cs if x in set(map(int, a.cols.split(',')))]
                if a.order == 'tunnels':
                    cs.sort(key=lambda c: -tunnels(grid, axis, c, b))
                for c in cs:
                    if time.time() - t0 > a.budget:
                        break
                    t = time.time()
                    r = attempt(win, grid, axis, c, b, a.timeout, a.engine, a.seeds, a.drop)
                    print('%dx%d drop %s %d+%d band %d: %s %.1fs' % (win.W, win.H, 'col' if axis == 0 else 'row', c,
                                                                     a.drop, b, 'ok' if r else '-',
                                                                     time.time() - t), flush=True)
                    if r:
                        win, grid = r
                        start[(axis, b)] = c
                        print(grid_text(grid, win.W, win.H), flush=True)
                        if a.out:
                            with open(a.out, 'a') as f:
                                f.write(json.dumps(dict(W=win.W, H=win.H, t=round(time.time() - t0, 1),
                                                        grid=grid_text(grid, win.W, win.H).split('\n'))) + '\n')
                        improved = True
                        break
                if improved:
                    break
            if improved:
                break
    print('best %dx%d after %.0fs' % (win.W, win.H, time.time() - t0))
    print(grid_text(grid, win.W, win.H))


if __name__ == '__main__':
    main()
