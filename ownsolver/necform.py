"""18.AH: necessity-only normal form (design rule) and its checker.

Pieces and rules: bmsolver/pieces.py (B accepts from 3 sides; S, I, T accept only from behind; B, O, T push ahead;
S pushes ahead and to both sides). A link p -> q exists iff p pushes in direction d and the tile q = step(p, d)
accepts d (or (p, d) is an output port). An OPEN SIDE is a push (p, d) of a splitter that is not a link.

normalize(grid, win):
  0. drop stray pieces (no input reaches them; they carry nothing).
  N4. every UNNECESSARY HOP -> storages: an underground entrance directly next to its exit (no tile between) that
     is the exit's only entrance passes under nothing and joins nothing. Both become storages T of its direction:
     each accepts only from behind and pushes ahead, like the entrance, so no link appears or disappears (the tunnel
     becomes a surface link). Steps 2-3 then turn the storages that are not needed into belts. A hop over empty
     tiles stays allowed (design rule).
  1. every splitter with exactly one linked output AHEAD (or an output port ahead) -> storage T of the same direction
     (same accept side, same push, two open sides fewer, links unchanged).
  2. NEEDED set = least fixed point: start from the open sides of REAL splitters (>= 2 linked outputs); a storage or a
     one-output splitter ("corner") is needed if some open side in the current set pushes into its tile from a
     direction that the replacement belt would accept; a needed corner adds its own open sides. Iterate.
  3. every storage / corner NOT needed -> the belt with its single output direction (B accepts more sides, but no
     remaining open side faces it from those sides, so no link appears).
Returns the new grid; the check below verifies: the link set is unchanged (apart from N4 tunnels, which become
surface links), every piece is reached, the flows (all drained outputs) are identical, and the necessity-only rules
hold.
Usage: python3 -I necform.py N H W GRIDFILE [--print]   (GRID / box blocks)"""
import sys, os
from fractions import Fraction
R = os.environ.get('BMROOT', os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check
from bmsolver.design import Design, flows
from bmsolver.pieces import push_dirs, accepts, step, opposite, UG_REACH


def sinks_of(win):
    return {(p, od) for (p, od), (k, v) in win.ports.items() if k == 'out'}


def links_of(g, win):
    d = Design(g); L = set((p, q) for p, q, k in d.links()); S = sinks_of(win)
    lk = {p: [] for p in g}
    for p, q, k in d.links():
        if k == 'push':
            for dd in push_dirs(g[p]):
                if step(p, dd) == q: lk[p].append(dd)
    for (p, od) in S:
        if p in g and od in push_dirs(g[p]): lk[p].append(od)
    return L, lk


def open_sides(g, lk, p):
    c = g[p]
    if c[0] != 'S': return []
    return [dd for dd in push_dirs(c) if dd not in lk[p]]


def hops(g):
    """the unnecessary hops (N4): [(entrance, exit, direction)] of the underground pairs with the exit directly
    ahead of the entrance and no other entrance feeding that exit"""
    feeds = {}
    for p, c in g.items():
        if c[0] == 'I':
            d = int(c[1])
            for n in range(1, UG_REACH + 1):
                if g.get(step(p, d, n)) == 'O%d' % d:
                    feeds.setdefault(step(p, d, n), []).append((p, d, n))
                    break
    return [(fs[0][0], q, fs[0][1]) for q, fs in feeds.items() if len(fs) == 1 and fs[0][2] == 1]


def unhop(g):
    """N4: every unnecessary hop -> a chain of storages of its direction"""
    g = dict(g)
    for p, q, d in hops(g):
        g[p] = g[q] = 'T%d' % d
    return g


def reached(g, win):
    d = Design(g); nxt = {}
    for p, q, k in d.links(): nxt.setdefault(p, []).append(q)
    st = [p for (p, od), (k, v) in win.ports.items() if k == 'in' and p in g]; seen = set()
    while st:
        p = st.pop()
        if p in seen: continue
        seen.add(p); st += nxt.get(p, [])
    return seen


def normalize(g0, win):
    g = unhop({p: c for p, c in g0.items() if p in reached(g0, win)})
    L, lk = links_of(g, win)
    for p, c in list(g.items()):
        if c[0] == 'S' and lk[p] == [int(c[1])]: g[p] = 'T' + c[1]
    L1, lk = links_of(g, win)
    assert L1 == L

    def belt_for(p):
        return 'B%d' % lk[p][0]

    triv = [p for p, c in g.items() if c[0] == 'T' or (c[0] == 'S' and len(lk[p]) == 1)]
    real = [p for p, c in g.items() if c[0] == 'S' and len(lk[p]) >= 2]
    srcs = [(p, dd) for p in real for dd in open_sides(g, lk, p)]
    needed = set(); frontier = list(srcs); used = set()
    while frontier:
        p, dd = frontier.pop()
        if (p, dd) in used: continue
        used.add((p, dd)); q = step(p, dd)
        if q in g and q in triv and q not in needed and accepts(belt_for(q), dd):
            needed.add(q)
            frontier += [(q, e) for e in open_sides(g, lk, q)]
    for p in triv:
        if p not in needed: g[p] = belt_for(p)
    return g


def nec_ok(g, win):
    """the necessity-only rules, checked from scratch on a grid"""
    L, lk = links_of(g, win); bad = []
    rch = reached(g, win)
    for p in g:
        if p not in rch: bad.append(('stray', p))
    for p, q, d in hops(g):
        bad.append(('unnecessary hop', p))
    triv = [p for p, c in g.items() if c[0] == 'T' or (c[0] == 'S' and len(lk[p]) == 1)]
    for p in triv:
        c = g[p]
        if c[0] == 'S' and lk[p] == [int(c[1])]: bad.append(('straight one-output splitter', p))
    real = [p for p, c in g.items() if c[0] == 'S' and len(lk[p]) >= 2]
    needed = set(); frontier = [(p, dd) for p in real for dd in open_sides(g, lk, p)]; used = set()
    while frontier:
        p, dd = frontier.pop()
        if (p, dd) in used: continue
        used.add((p, dd)); q = step(p, dd)
        if q in g and q in triv and q not in needed and accepts('B%d' % lk[q][0], dd):
            needed.add(q); frontier += [(q, e) for e in open_sides(g, lk, q)]
    for p in triv:
        if p not in needed: bad.append(('unneeded ' + g[p], p))
    return bad


def drained(g, win):
    d = Design(g); srcs = {}
    for (p, od), (k, v) in win.ports.items():
        if k == 'in': srcs[p] = [a + Fraction(b, win.D) for a, b in zip(srcs.get(p, [0] * win.ncom), v)]
    return flows(d, srcs, sinks_of(win))[1]


def read_grids(fn, H):
    L = open(fn).read().splitlines(); i = 0; out = []
    while i < len(L):
        if L[i].startswith('GRID') or L[i].startswith('box'):
            rows = [r.split() for r in L[i + 1:i + 1 + H]]; i += H + 1
            out.append({(x, y): c for y, row in enumerate(rows) for x, c in enumerate(row) if c != '..'})
        else: i += 1
    return out


def show(g, W, H):
    return '\n'.join(' '.join(g.get((x, y), '..') for x in range(W)) for y in range(H))


if __name__ == '__main__':
    N, H, W = map(int, sys.argv[1:4]); win = balancer_window(N, N, W, H, list(range(N)), list(range(N)))
    if '--in' in sys.argv:
        ins = [int(v) for v in sys.argv[sys.argv.index('--in') + 1].split(',')]; outs = [int(v) for v in sys.argv[sys.argv.index('--out') + 1].split(',')]
        win = balancer_window(N, N, W, H, ins, outs)
    gs = read_grids(sys.argv[4], H); nf = set(); n = ok = changed = 0; fails = []
    for g in gs:
        n += 1
        r0 = exact_check(win, g)
        h = normalize(g, win)
        L0, _ = links_of(unhop({p: c for p, c in g.items() if p in reached(g, win)}), win); L1, _ = links_of(h, win)
        good = r0[0] and exact_check(win, h)[0] and L0 == L1 and drained(g, win) == drained(h, win) and not nec_ok(h, win)
        ok += good; changed += h != g
        if not good: fails.append((n, r0, nec_ok(h, win)))
        nf.add(show(h, W, H))
        if '--print' in sys.argv: print('LAYOUT %d\n%s\n -> normal form\n%s' % (n, show(g, W, H), show(h, W, H)))
    print('NECFORM layouts %d lemma-ok %d changed %d distinct-normal-forms %d fails %d' % (n, ok, changed, len(nf), len(fails)))
    for f in fails[:10]: print('FAIL', f)
