"""Theorem Q measurement (RESEARCH 12.2; diagnostic only, no claim rests on it): how much the quotient of colreach
border states by (shape, G, V) shrinks the frontier, width by width.
  qcount.py N H D MAXW [--quotient]
A border state's flows are per-item vectors on its slots (westward belts, eastward promises, open hops). sigma is
the state with every flow vector blanked, G the per-slot totals, V the span of u_c - u_0 over the items (u_c: item
c's flow on every slot) as an exact reduced row echelon basis. Default: the plain colreach search (states kept as
colreach does, hop distances by dominance). Each width prints the new states, all states, the Q classes among them
and the classes left after dominance (same sigma and G, V containing another class's V, hop distances no smaller),
all counted as (key, hop distances) pairs. --quotient: the search keeps one state per Q class instead, which
measures the growth of the quotient itself."""
import os
import sys
import time
from fractions import Fraction
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
from bmsolver.colreach import Problem, split_dist  # noqa: E402


def isvec(v, n):
    return isinstance(v, tuple) and len(v) == n and all(isinstance(x, int) for x in v)


def blank(x, n, out):
    """x with each flow vector replaced by '*'; the vectors go to out in order"""
    if isvec(x, n):
        out.append(x)
        return '*'
    if isinstance(x, tuple):
        return tuple(blank(y, n, out) for y in x)
    return x


def rref(rows):
    m = [[Fraction(x) for x in r] for r in rows if any(r)]
    piv, r = [], 0
    for c in range(len(m[0]) if m else 0):
        p = next((i for i in range(r, len(m)) if m[i][c]), None)
        if p is None:
            continue
        m[r], m[p] = m[p], m[r]
        m[r] = [x / m[r][c] for x in m[r]]
        for i in range(len(m)):
            if i != r and m[i][c]:
                m[i] = [a - m[i][c] * b for a, b in zip(m[i], m[r])]
        piv.append(c)
        r += 1
    return tuple(tuple(x) for x in m[:r])


def qkey(k, n):
    vs = []
    sig = blank(k, n, vs)
    G = tuple(sum(v) for v in vs)
    return sig, G, rref([[v[c] - v[0] for v in vs] for c in range(1, n)])


def inside(a, b):
    """span(a) is a subspace of span(b) (both RREF bases)"""
    return not a or (len(rref(list(b) + list(a))) == len(b))


def antichain(best):
    """classes left when (sigma, G, V, dist) is dropped for another (sigma, G, V', dist') with V' in V, dist' <= dist"""
    groups = {}
    for (sig, G, V), dl in best.items():
        for d in dl:
            groups.setdefault((sig, G), []).append((len(V), V, d))
    left = 0
    for vs in groups.values():
        vs.sort(key=lambda t: (t[0], t[2]))
        keep = []
        for _, V, d in vs:
            if not any(all(a <= b for a, b in zip(e, d)) and inside(U, V) for U, e in keep):
                keep.append((V, d))
        left += len(keep)
    return left


def npairs(best):
    return sum(len(dl) for dl in best.values())


def main():
    n, H, D, maxw = map(int, sys.argv[1:5])
    quot = '--quotient' in sys.argv
    P = Problem(H, n, D, list(range(n)), list(range(n)), tuple([D // n] * n))
    print('%d:%d %d tall, D=%d, %s' % (n, n, H, D, 'quotient search' if quot else 'plain search'), flush=True)
    best, qk, front, t0 = {}, {}, [P.start()], time.time()
    for wdt in range(1, maxw + 1):
        nxt = []
        for s in front:
            for ns in P.step(s):
                k, d = split_dist(ns)
                lst = best.setdefault(qkey(k, n) if quot else k, [])
                if any(all(a <= b for a, b in zip(o, d)) for o in lst):
                    continue
                lst[:] = [o for o in lst if not all(b <= a for a, b in zip(o, d))] + [d]
                nxt.append(ns)
                if P.final(ns):
                    print('width %d: FOUND' % wdt, flush=True)
                    return
        if quot:
            print('width %d: new %d total %d dominance %d %.0fs' % (wdt, len(nxt), npairs(best), antichain(best), time.time() - t0), flush=True)
        else:
            q = {}
            for k, dl in best.items():
                if k not in qk:
                    qk[k] = qkey(k, n)
                q.setdefault(qk[k], set()).update(dl)
            print('width %d: new %d total %d qclasses %d dominance %d %.0fs' % (wdt, len(nxt), npairs(best), npairs(q), antichain(q), time.time() - t0), flush=True)
        if not nxt:
            print('width %d: no new states' % wdt)
            return
        front = nxt


if __name__ == '__main__':
    main()
