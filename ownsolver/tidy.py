"""Tidy a valid layout by local moves that keep it exact: fewer splitters, fewer pieces, splitters off the edge.

  python3 ownsolver/tidy.py SPEC.json GRID.txt [--out FILE] [--reach R]

GRID holds one row per line, 2 chars per tile ('..' empty). Moves, each kept only when the result passes
common.exact_check and bmsolver/check.py and lowers the cost (splitters, pieces, splitters in the end columns,
splitters on the border), compared in that order:
  - a splitter becomes a belt facing any way it pushes (straight on, or a curve to either side);
  - a splitter moves to a belt or empty tile up to --reach steps away (any facing), its old tile becomes a belt
    (any facing) or empty, and the pieces that no longer carry flow go (this can free a whole side branch);
  - a belt turns to face another way (pieces left without flow go: a shortcut past a detour);
  - a belt is removed.
Pieces no input reaches are dropped after every move. Repeats until no move helps."""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'tests'))
from common import from_json, parse_grid, exact_check, check_py, reachable, grid_text  # noqa: E402
from bmsolver.pieces import push_dirs  # noqa: E402


def valid(win, g):
    try:
        return exact_check(win, g)[0] and check_py(win, g)[0]
    except KeyError:            # design.flows on a layout with no piece on an output port tile: not valid
        return False


def cost(win, g):
    sp = [p for p, c in g.items() if c[0] == 'S']
    return (len(sp), len(g), sum(p[0] in (0, win.W - 1) for p in sp),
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


def win_tiles(win):
    return [(x, y) for x in range(win.W) for y in range(win.H)]


def tidy(win, g, reach=4, log=None):
    g = reachable(win, g)
    best = cost(win, g)
    improved = True
    while improved:
        improved = False
        for h in moves(win, g, reach):
            h = reachable(win, h)
            k = cost(win, h)
            if k < best and valid(win, h):
                g, best, improved = h, k, True
                if log:
                    log('cost %s' % (best,))
                break
    return g


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('spec')
    ap.add_argument('grid')
    ap.add_argument('--out', default='')
    ap.add_argument('--reach', type=int, default=4)
    a = ap.parse_args()
    win = from_json(json.load(open(a.spec)))
    win.fixed = {}
    g = {p: v for p, v in parse_grid(open(a.grid).read().strip()).items() if v}
    if not valid(win, g):
        sys.exit('input fails the exact check')
    g = tidy(win, g, a.reach, log=lambda s: print(s, flush=True))
    assert valid(win, g)
    text = grid_text(g, win.W, win.H)
    print('splitters %d pieces %d' % cost(win, g)[:2])
    print(text)
    if a.out:
        open(a.out, 'w').write(text + '\n')


if __name__ == '__main__':
    main()
