"""18.AH outside-review item 2: LNS neighbourhoods beyond bands, on ownsolver/lns.py's driver pieces (imported read-only).
A step deletes line c (axis 0 column, 1 row) and lets bmown re-solve a FREE set in the box one line smaller; every
other live tile stays fixed. Free set = a thin band of width B around the seam (default 2) plus X:
  band  X = the band of width --size (lns.py's neighbourhood; the control)
  rect  X = an a x a rectangle (--size a) crossing the seam, every position along the seam with stride a//2
  ball  X = every tile within Chebyshev radius --r of one real splitter (S with >= 2 linked outputs) that lies within
        --size lines of the seam; one attempt per such splitter
  path  X = every flow path through the seam: the pass-through chains (belts, tunnels, storage, one-output splitters)
        that touch line c, followed both ways up to and including their real splitters / ports; one attempt per seam
Every find is re-checked exactly (common.exact_check) before it is kept.
  python3 -I lns2.py SPEC SEED --nbhd band|rect|ball|path [--size K] [--r R] [--thin B] [--timeout S] [--axes 0,1]
                     [--budget S] [--storage] [--out FILE] [--seeds K]"""
import argparse, json, os, sys, time
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
sys.path[:0] = [os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), R]
import lns
from common import from_json, parse_grid, exact_check, reachable, grid_text
from bmsolver.design import Design


def links(g):
    nxt, prv = {}, {}
    for p, q, k in Design(g).links():
        nxt.setdefault(p, set()).add(q); prv.setdefault(q, set()).add(p)
    return nxt, prv


def real_splitters(g, nxt):
    return {p for p, v in g.items() if v[0] == 'S' and len(nxt.get(p, ())) >= 2}


def path_set(g, axis, c):
    nxt, prv = links(g); real = real_splitters(g, nxt)
    st = [p for p in g if p[axis] == c]; seen = set()
    while st:
        p = st.pop()
        if p in seen: continue
        seen.add(p)
        if p in real and p[axis] != c: continue                     # stop at a real splitter (kept free)
        st += list(nxt.get(p, ())) + list(prv.get(p, ()))
    return seen


def candidates(g, win, axis, c, a):
    n_other = win.H if axis == 0 else win.W
    if a.nbhd == 'band':
        lo = c - a.size // 2
        yield 'band%d' % a.size, {p for p in all_tiles(win) if lo <= p[axis] < lo + a.size}
    elif a.nbhd == 'rect':
        lo = c - a.size // 2
        for o in range(0, max(1, n_other - a.size + 1), max(1, a.size // 2)):
            yield 'rect%d@%d' % (a.size, o), {p for p in all_tiles(win) if lo <= p[axis] < lo + a.size and o <= p[1 - axis] < o + a.size}
    elif a.nbhd == 'ball':
        nxt, prv = links(g)
        for s in sorted(real_splitters(g, nxt)):
            if abs(s[axis] - c) > a.size: continue
            yield 'ball%d@%d,%d' % (a.r, s[0], s[1]), {p for p in all_tiles(win) if max(abs(p[0] - s[0]), abs(p[1] - s[1])) <= a.r}
    elif a.nbhd == 'path':
        yield 'path', path_set(g, axis, c)


def all_tiles(win):
    return [(x, y) for x in range(win.W) for y in range(win.H)]


def attempt(win, grid, axis, c, X, a):
    w2 = lns.smaller(win, axis, c, a.drop)
    if w2 is None: return None
    g2 = lns.drop(grid, axis, c, a.drop)
    free = set()
    lo = c - a.thin // 2
    for p in all_tiles(w2):
        if lo <= p[axis] < lo + a.thin: free.add(p)
    for p in X:                                                     # original coordinates -> after the drop
        if c <= p[axis] < c + a.drop: continue
        q = list(p)
        if p[axis] >= c + a.drop: q[axis] -= a.drop
        free.add(tuple(q))
    live = reachable(w2, g2)
    w2.fixed = {p: live.get(p) for p in all_tiles(w2) if p not in free and p not in g2.keys() - live.keys()}
    text = lns.solve(w2, a.timeout, 'own', a.seeds)
    if text is None: return None
    w2.fixed = {}
    g = reachable(w2, {p: v for p, v in parse_grid(text).items() if v})
    ok, why = exact_check(w2, g)
    if not ok: raise RuntimeError('find fails the exact check: %s' % why)
    return w2, g, len(free)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('spec'); ap.add_argument('seed')
    ap.add_argument('--nbhd', default='band', choices=['band', 'rect', 'ball', 'path'])
    ap.add_argument('--size', type=int, default=6); ap.add_argument('--r', type=int, default=2)
    ap.add_argument('--thin', type=int, default=2); ap.add_argument('--drop', type=int, default=1)
    ap.add_argument('--timeout', type=float, default=60); ap.add_argument('--axes', default='0')
    ap.add_argument('--budget', type=float, default=3600); ap.add_argument('--seeds', type=int, default=1)
    ap.add_argument('--storage', action='store_true'); ap.add_argument('--out', default='')
    a = ap.parse_args()
    if a.storage: lns.EXTRA = ('--storage',)
    win = from_json(json.load(open(a.spec))); win.fixed = {}
    grid = {p: v for p, v in parse_grid(open(a.seed).read().strip()).items() if v}
    ok, why = exact_check(win, grid)
    if not ok: sys.exit('seed fails the exact check: %s' % why)
    grid = reachable(win, grid)
    t0, improved, tries = time.time(), True, 0
    while improved and time.time() - t0 < a.budget:
        improved = False
        for axis in map(int, a.axes.split(',')):
            n = win.W if axis == 0 else win.H
            for c in range(1, n - a.drop):
                for name, X in candidates(grid, win, axis, c, a):
                    if time.time() - t0 > a.budget: break
                    t = time.time(); tries += 1
                    r = attempt(win, grid, axis, c, X, a)
                    print('%dx%d drop %s %d %s free %s: %s %.1fs' % (win.W, win.H, 'col' if axis == 0 else 'row', c, name,
                          r[2] if r else '-', 'ok' if r else '-', time.time() - t), flush=True)
                    if r:
                        win, grid, _ = r
                        print(grid_text(grid, win.W, win.H), flush=True)
                        if a.out:
                            with open(a.out, 'a') as f:
                                f.write(json.dumps(dict(W=win.W, H=win.H, t=round(time.time() - t0, 1), nbhd=name,
                                                        grid=grid_text(grid, win.W, win.H).split('\n'))) + '\n')
                        improved = True; break
                if improved: break
            if improved: break
    print('best %dx%d after %.0fs, %d attempts' % (win.W, win.H, time.time() - t0, tries))
    print(grid_text(grid, win.W, win.H))


if __name__ == '__main__':
    main()
