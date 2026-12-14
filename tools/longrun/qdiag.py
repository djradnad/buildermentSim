"""RESEARCH 12.7 diagnostics (no claim rests on this file): what drives colreach's growth, and how small the
item-free objects of 12.7 are. Three modes:

  qdiag.py nodes N H D MAXW
      plain colreach BFS (as qcount.py). Per width: states; shapes sigma (flows blanked); nodes (sigma, G) with G the
      per-slot totals; item tuples per node (mean, max); the per-item lattice size |L(node)| = prod over slots of
      (G_slot + 1) (mean, max); classes after the top/bottom flip (with items reversed); states dominated by a
      shape-level relaxation (an 'X' west slot read as empty, an ACC0 east slot read as NOACC) that is also present.

  qdiag.py totals N H D MAXW
      colreach with ONE commodity (totals only): the (sigma, G) graph. Prints its size per width and whether it closes.

  qdiag.py proj N H D MAXW C
      the 2-commodity projection P_C: item C (input row C) against the rest, outputs (D/N, D - D/N) each. Every N:N
      layout at height H projects to a P_C layout of the same width (exact relaxation), so IMPOSSIBLE here closes
      N:N at height H for every width (scope: units of 1/D per item, as colreach), and the FOUND width is a lower
      bound on L_N(H) at that D.
"""
import os
import sys
import time
from collections import Counter
sys.path.insert(0, os.environ.get('BMROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')))
from bmsolver.colreach import Problem, split_dist, mirror, search, NOACC, ACC0  # noqa: E402


class GroupProblem(Problem):
    """colreach with input rows grouped into commodities and a per-commodity net target per line"""

    def __init__(self, H, D, in_rows, comm_of_row, nc, out_rows, out_vec, net):
        self.comm_of_row, self.net = comm_of_row, net
        super().__init__(H, nc, D, in_rows, out_rows, out_vec)

    def start(self):
        rows = []
        for y in range(self.H):
            w = None
            if y in self.in_rows:
                v = [0] * self.nc
                v[self.comm_of_row[y]] = self.D
                w = ('W', tuple(v))
            rows.append((w, NOACC, (), None))
        return tuple(rows)

    def net_ok(self, st):
        tot = [0] * self.nc
        for w, e, hw, he in st:
            vs = []
            if w is not None and w[0] == 'W':
                vs.append((1, w[1]))
            vs += [(1, v) for n, v in hw]
            if e not in (NOACC, ACC0):
                vs.append((-1, e))
            if he is not None:
                vs.append((-1, he[1]))
            for s, v in vs:
                for i, x in enumerate(v):
                    tot[i] += s * x
        return tuple(tot) == self.net


def isvec(v, n):
    return isinstance(v, tuple) and len(v) == n and all(isinstance(x, int) for x in v)


def blank(x, n, out):
    if isvec(x, n):
        out.append(x)
        return '*'
    if isinstance(x, tuple):
        return tuple(blank(y, n, out) for y in x)
    return x


def relax(st):
    """the shape-level relaxations of st that dominate it (one slot changed)"""
    res = []
    for y, (w, e, hw, he) in enumerate(st):
        if w is not None and w[0] == 'X':
            res.append(st[:y] + ((None, e, hw, he),) + st[y + 1:])
        if e == ACC0:
            res.append(st[:y] + ((w, NOACC, hw, he),) + st[y + 1:])
    return res


def nodes(n, H, D, maxw):
    P = Problem(H, n, D, list(range(n)), list(range(n)), tuple([D // n] * n))
    best, seen, front, t0 = {}, set(), [P.start()], time.time()
    seen.add(P.start())
    for wdt in range(1, maxw + 1):
        nxt = []
        for s in front:
            for ns in P.step(s):
                k, d = split_dist(ns)
                lst = best.setdefault(k, [])
                if any(all(a <= b for a, b in zip(o, d)) for o in lst):
                    continue
                lst[:] = [o for o in lst if not all(b <= a for a, b in zip(o, d))] + [d]
                nxt.append(ns)
                seen.add(ns)
                if P.final(ns):
                    print('width %d: FOUND' % wdt, flush=True)
                    return
        sig, node, lat = set(), Counter(), {}
        for k in best:
            vs = []
            sg = blank(k, n, vs)
            sig.add(sg)
            G = tuple(sum(v) for v in vs)
            node[(sg, G)] += 1
            if (sg, G) not in lat:
                p = 1
                for g in G:
                    p *= g + 1
                lat[(sg, G)] = p
        flip = len({min(s, mirror(s), key=repr) for s in seen})
        dom = sum(1 for s in seen if any(r in seen for r in relax(s)))
        tv = list(node.values())
        lv = list(lat.values())
        print('width %d: new %d keys %d shapes %d nodes %d tuples/node mean %.1f max %d |L| mean %.1f max %d '
              'flip-classes %d (of %d states) shape-dominated %d  %.0fs'
              % (wdt, len(nxt), len(best), len(sig), len(node), sum(tv) / len(tv), max(tv), sum(lv) / len(lv),
                 max(lv), flip, len(seen), dom, time.time() - t0), flush=True)
        if not nxt:
            print('width %d: no new states' % wdt)
            return
        front = nxt


def totals(n, H, D, maxw):
    rows = list(range(n))
    P = GroupProblem(H, D, rows, {y: 0 for y in rows}, 1, rows, (D,), (n * D,))
    r, wdt, seen, fin = search(P, maxw, log=lambda s: print(s, flush=True))
    print('totals graph: %s at width %d' % (r, wdt))


def proj(n, H, D, maxw, c):
    assert D % n == 0
    rows = list(range(n))
    P = GroupProblem(H, D, rows, {y: (0 if y == c else 1) for y in rows}, 2, rows, (D // n, D - D // n),
                     (D, (n - 1) * D))
    print('projection P_%d of %d:%d at %d tall, D=%d' % (c, n, n, H, D), flush=True)
    r, wdt, seen, fin = search(P, maxw, log=lambda s: print(s, flush=True))
    print('projection P_%d: %s at width %d' % (c, r, wdt))


def main():
    mode = sys.argv[1]
    a = list(map(int, sys.argv[2:]))
    {'nodes': nodes, 'totals': totals, 'proj': proj}[mode](*a)


if __name__ == '__main__':
    main()
