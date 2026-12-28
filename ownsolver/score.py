"""The space score inside one box (design rule, john): a layout's used space in three planes that are never traded
against each other,
  surface  tiles with a piece
  under    (tile, axis) covered by an underground line, ends included
  spill    tiles outside the box, or empty tiles, that an open splitter side pushes into
A beats B (same box and ports, also up to the top/bottom mirror) when each plane of A is a subset of B's, and either
one is a proper subset, or all are equal and A has fewer corner (one-output) splitters.
A solve is a dict with grid (rows of 2-char cells), ins and outs ([x, y, direction the items move])."""
DX = [(0, -1), (-1, 0), (0, 1), (1, 0)]


def cells(s):
    return {(x, y): r[2 * x:2 * x + 2] for y, r in enumerate(s['grid']) for x in range(len(r) // 2)
            if r[2 * x:2 * x + 2] != '..'}


def accepts(c, d):
    return c[0] == 'B' and int(c[1]) != (d + 2) % 4 or c[0] in 'SIT' and int(c[1]) == d


def resources(s, flip=False):
    """(ports, (surface, under, spill), corners); flip: of the top/bottom mirror image"""
    g = cells(s)
    H, W = len(s['grid']), len(s['grid'][0]) // 2
    ins, outs = [tuple(p) for p in s['ins']], {tuple(p) for p in s['outs']}
    if flip:
        f = lambda d: {0: 2, 2: 0}.get(d, d)
        g = {(x, H - 1 - y): c[0] + str(f(int(c[1]))) for (x, y), c in g.items()}
        ins, outs = [(x, H - 1 - y, f(d)) for x, y, d in ins], {(x, H - 1 - y, f(d)) for x, y, d in outs}
    under, spill, corners = set(), set(), 0
    for (x, y), c in g.items():
        d = int(c[1])
        if c[0] == 'I':
            t, q = [(x, y)], (x, y)
            while True:
                q = (q[0] + DX[d][0], q[1] + DX[d][1])
                t.append(q)
                if g.get(q) == 'O%d' % d:
                    under |= {(p, d % 2) for p in t}
                    break
                if not (0 <= q[0] < W and 0 <= q[1] < H):
                    break
        if c[0] == 'S':
            n = 0
            for e in range(4):
                if e == (d + 2) % 4:
                    continue
                q = (x + DX[e][0], y + DX[e][1])
                if (x, y, e) in outs or q in g and accepts(g[q], e):
                    n += 1
                elif q not in g:
                    spill.add(q)
            corners += n == 1
    return (tuple(sorted(ins)), tuple(sorted(outs))), (frozenset(g), frozenset(under), frozenset(spill)), corners


def beats(a, b):
    return a[0] == b[0] and all(p <= q for p, q in zip(a[1], b[1])) and (a[1] != b[1] or a[2] < b[2])


def kept(solves):
    """indices of the solves that no other solve (or its mirror image) beats"""
    R = [resources(s) for s in solves]
    by = {}                                            # only layouts with the same ports can beat each other
    for j, s in enumerate(solves):
        for r in (R[j], resources(s, True)):
            by.setdefault(r[0], []).append((j, r))
    return [i for i in range(len(solves)) if not any(j != i and beats(r, R[i]) for j, r in by[R[i][0]])]


def planes(s):
    """(empty, underground, spill) tile counts of one solve"""
    _, (surf, under, spill), _ = resources(s)
    return len(s['grid']) * len(s['grid'][0]) // 2 - len(surf), len(under), len(spill)
