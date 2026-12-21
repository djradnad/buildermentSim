"""Tidy a valid layout by local moves that keep it exact: least gold first (john's clean-up goal), then the most
empty tiles open to the outside, then the largest empty gap, then fewer splitters and splitters off the edge.

  python3 ownsolver/tidy.py SPEC.json GRID.txt [--out FILE] [--reach R] [--compound]

GRID holds one row per line, 2 chars per tile ('..' empty). Moves, each kept only when the result passes
common.exact_check and bmsolver/check.py, lowers the cost, and gives every output its full planned rate in the
game simulator (bmsolver/gsim: at least 99% of the port's rate in items/min, and common.gsim_one: each input alone,
then all fed; --nogsim skips both). The input must pass the same checks, and the result is checked again. This
optimises gold under the catalogue rule (the exact property plus full in-game throughput), not in-game mixing:
splitters can lock so that an output carries fewer item kinds in the game; --min-items N also requires N kinds on
every output in gsim. The cost, compared in this order:
  - gold to build (game data, bmsolver/cleanup.GOLD: belt 4, splitter 10, each underground end 10);
  - empty tiles connected to the outside through empty tiles (more is better: room for outside builds);
  - the largest connected empty area (more is better: an inner gap outside builds can hop through);
  - splitters, splitters in the end columns, splitters on the border.
The moves:
  - a splitter becomes a belt facing any way it pushes (straight on, or a curve to either side);
  - a splitter moves to a belt or empty tile up to --reach steps away (any facing), its old tile becomes a belt
    (any facing) or empty, and the pieces that no longer carry flow go (this can free a whole side branch);
  - a belt turns to face another way (pieces left without flow go: a shortcut past a detour);
  - a belt is removed;
  - a straight run of belts becomes an underground pair (entrance at its start, exit at its end, the belts between go);
  - an underground pair becomes belts over empty tiles: a shortest route from entrance to exit, straight or around
    pieces in the way (cheaper when the route is short);
  - (only when no single move helps, --compound) two edits at once: a splitter becomes a belt, or any piece goes, or
    an underground end becomes a belt, or a whole underground pair becomes belts (as above), together with any piece
    (or empty) on a tile up to 2 steps from it.
Pieces no input reaches are dropped after every move. Repeats until no move helps."""
import argparse
import itertools
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'tests'))
from common import from_json, parse_grid, exact_check, check_py, reachable, grid_text, gsim_one  # noqa: E402
from bmsolver.pieces import push_dirs, step, UG_REACH  # noqa: E402
from bmsolver.cleanup import GOLD  # noqa: E402

ITEMS = ['Copper Ore', 'Iron Ore', 'Stone', 'Coal', 'Wood Log', 'Tungsten Ore']
USE_GSIM = True
MIN_ITEMS = 0           # --min-items N: every output must also carry at least N item kinds in gsim (in-game mixing)

CODES = [None] + ['%s%d' % (k, d) for k in 'BSIO' for d in range(4)]


def valid(win, g):
    try:
        return exact_check(win, g)[0] and check_py(win, g)[0]
    except KeyError:            # defensive: a checker indexing a port the layout leaves empty
        return False


def gsim_ok(win, g):
    """every output port gets its planned rate (items/min) in the game simulator, and gsim_one passes (each input
    alone gives every output its share; all fed, every output its total)"""
    if not USE_GSIM:
        return True
    from bmsolver import gsim
    if win.ncom > len(ITEMS):
        raise SystemExit('gsim check: more commodities than item names')
    rep = gsim.run(win, g, [], items=ITEMS[:win.ncom], per_unit=480 / win.D, recipes=[])
    for (p, d), (k, v) in win.ports.items():
        if k != 'out':
            continue
        want = sum(v) * 480 / win.D
        got = rep['outputs'].get('%d,%d' % step(p, d, 2), {})
        vals = list(got.values()) if isinstance(got, dict) else []
        if sum(vals) < want * 0.99:
            return False
        if MIN_ITEMS and sum(1 for x in vals if x > 0.01 * want) < MIN_ITEMS:
            return False
    return gsim_one(win, g)[0]


def empty_areas(win, g):
    """(empty tiles connected to the outside, size of the largest connected empty area)"""
    free = {(x, y) for x in range(win.W) for y in range(win.H) if (x, y) not in g}
    seen, outside, largest = set(), 0, 0
    for s in sorted(free):
        if s in seen:
            continue
        comp, stack, edge = 0, [s], False
        seen.add(s)
        while stack:
            p = stack.pop()
            comp += 1
            edge |= p[0] in (0, win.W - 1) or p[1] in (0, win.H - 1)
            for d in range(4):
                q = step(p, d)
                if q in free and q not in seen:
                    seen.add(q)
                    stack.append(q)
        outside += comp if edge else 0
        largest = max(largest, comp)
    return outside, largest


def cost(win, g):
    sp = [p for p, c in g.items() if c[0] == 'S']
    out_e, gap = empty_areas(win, g)
    return (sum(GOLD[c[0]] for c in g.values()), -out_e, -gap, len(sp), sum(p[0] in (0, win.W - 1) for p in sp),
            sum(p[0] in (0, win.W - 1) or p[1] in (0, win.H - 1) for p in sp))


def moves(win, g, reach=4):
    """candidate layouts, cheapest kinds first"""
    for p, c in sorted(g.items()):
        if c[0] == 'S':
            for d in push_dirs(c):
                yield {**g, p: 'B%d' % d}
    for p, c in sorted(g.items()):
        if c[0] == 'S':
            for q in sorted(win_tiles(win)):
                dist = abs(q[0] - p[0]) + abs(q[1] - p[1])
                if not 0 < dist <= reach or q in g and g[q][0] != 'B':     # onto a belt or an empty tile
                    continue
                for e in range(4):
                    for old in [None] + ['B%d' % f for f in range(4)]:
                        h = {**g, q: 'S%d' % e}
                        if old is None:
                            del h[p]
                        else:
                            h[p] = old
                        yield h
    for p, c in sorted(g.items()):
        if c[0] == 'B':
            for d in range(4):
                if 'B%d' % d != c:
                    yield {**g, p: 'B%d' % d}
    for p, c in sorted(g.items()):
        if c[0] == 'B':
            yield {k: v for k, v in g.items() if k != p}
    for p, c in sorted(g.items()):                                      # belt run p .. q -> underground p .. q
        if c[0] != 'B':
            continue
        d = int(c[1])
        for n in range(2, UG_REACH + 1):
            q = step(p, d, n)
            if g.get(step(p, d, n - 1)) != c or not win.inside(q):
                break
            if g.get(q) != c:
                continue
            h = {k: v for k, v in g.items() if not any(k == step(p, d, i) for i in range(1, n))}
            h[p], h[q] = 'I%d' % d, 'O%d' % d
            yield h
    for p, c in sorted(g.items()):                                      # underground p .. q -> belts over empties
        if c[0] != 'I':
            continue
        d = int(c[1])
        for n in range(1, UG_REACH + 1):
            q = step(p, d, n)
            if g.get(q) == 'O%d' % d:
                for path in belt_paths(win, g, p, q):
                    h = dict(g)
                    for t in path[1:-1]:
                        h.pop(t, None)                                  # (the straight hop's tiles stay empty)
                    for t, u in zip(path, path[1:]):
                        h[t] = 'B%d' % next(e for e in range(4) if step(t, e) == u)
                    h[q] = 'B%d' % d
                    yield h
                break


def belt_paths(win, g, p, q, maxlen=7):
    """shortest belt routes p .. q through empty tiles (4-connected, inside the window): the straight run when it
    is free, and a shortest detour around pieces in the way (each at most maxlen tiles)"""
    from collections import deque
    prev, dq = {p: None}, deque([p])
    while dq:
        t = dq.popleft()
        if t == q:
            break
        for e in range(4):
            u = step(t, e)
            if u in prev or not win.inside(u) or (u in g and u != q):
                continue
            prev[u] = t
            dq.append(u)
    if q not in prev:
        return []
    path, t = [], q
    while t is not None:
        path.append(t)
        t = prev[t]
    path.reverse()
    return [path] if len(path) <= maxlen else []


def compound(win, g):
    """two edits at once (see the module doc): a primary edit and one tile within 2 steps"""
    prim = []                                   # (tiles the edit is about, {tile: new code or None})
    for p, c in sorted(g.items()):
        if c[0] == 'S':
            prim += [([p], {p: 'B%d' % d}) for d in range(4)]
        if c[0] in 'IO':
            prim.append(([p], {p: 'B' + c[1]}))
        prim.append(([p], {p: None}))
        if c[0] == 'I':                         # a whole underground pair becomes belts over empty tiles
            d = int(c[1])
            for n in range(1, UG_REACH + 1):
                q = step(p, d, n)
                if g.get(q) == 'O%d' % d:
                    for path in belt_paths(win, g, p, q):
                        ed = {t: 'B%d' % next(e for e in range(4) if step(t, e) == u) for t, u in zip(path, path[1:])}
                        ed[q] = 'B%d' % d
                        prim.append((path, ed))
                    break
    for (ps, ed) in prim:
        near = set()
        for p in ps:
            for dx, dy in itertools.product(range(-2, 3), repeat=2):
                near.add((p[0] + dx, p[1] + dy))
        for q in sorted(near):
            if not win.inside(q):
                continue
            for b in CODES:
                if ed.get(q, g.get(q)) == b:            # (on a tile of the primary edit, b replaces its code)
                    continue
                h = dict(g)
                for t, v in list(ed.items()) + [(q, b)]:
                    if v is None:
                        h.pop(t, None)
                    else:
                        h[t] = v
                yield h


def win_tiles(win):
    return [(x, y) for x in range(win.W) for y in range(win.H)]


def tidy(win, g, reach=4, log=None, use_compound=False):
    g = reachable(win, g)
    best = cost(win, g)
    improved = True
    while improved:
        improved = False
        for gen in (moves(win, g, reach),) + ((compound(win, g),) if use_compound else ()):
            for h in gen:
                h = reachable(win, h)
                k = cost(win, h)
                if k < best and valid(win, h) and gsim_ok(win, h):
                    g, best, improved = h, k, True
                    if log:
                        log('cost %s' % (best,))
                    break
            if improved:
                break
    return g


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('spec')
    ap.add_argument('grid')
    ap.add_argument('--out', default='')
    ap.add_argument('--reach', type=int, default=4)
    ap.add_argument('--compound', action='store_true')
    ap.add_argument('--nogsim', action='store_true')
    ap.add_argument('--min-items', type=int, default=0)
    a = ap.parse_args()
    global USE_GSIM, MIN_ITEMS
    USE_GSIM, MIN_ITEMS = not a.nogsim, a.min_items
    win = from_json(json.load(open(a.spec)))
    win.fixed = {}
    g = {p: v for p, v in parse_grid(open(a.grid).read().strip()).items() if v}
    if not valid(win, g):
        sys.exit('input fails the exact check')
    if USE_GSIM and not gsim_ok(win, g):
        sys.exit('input fails gsim')
    g = tidy(win, g, a.reach, log=lambda s: print(s, flush=True), use_compound=a.compound)
    assert valid(win, g) and gsim_ok(win, g)
    text = grid_text(g, win.W, win.H)
    k = cost(win, g)
    print('gold %d outside-empty %d gap %d splitters %d pieces %d' % (k[0], -k[1], -k[2], k[3], len(g)))
    print(text)
    if a.out:
        open(a.out, 'w').write(text + '\n')


if __name__ == '__main__':
    main()
