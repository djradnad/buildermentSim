"""The space score inside one box (design rule, john): a layout's space in three planes that are never traded
against each other. The real planes:
  surface  tiles with a piece
  under    (tile, direction) covered by an underground line, ends included: an exit only takes items from an
           entrance of its own direction, so tunnels of opposite directions can share a tile
  spill    tiles outside the box, or empty tiles, that an open splitter side pushes into
What counts is the space a neighbour outside the box could really use (john 12-28):
  usable tiles   an empty tile joined to the outside through empty tiles, or in a pocket that a hop of new pieces
                 from outside can both land in and leave from (a lone enclosed tile never is)
  usable lanes   (tile, direction) that some hop of new pieces can run through: entrance and exit on usable tiles, a usable
                 tile behind the entrance and after the exit, 1..REACH tiles apart, no lane tile covered
  clean tiles    usable tiles no open splitter side pushes into
  The tiles just outside the box at the inputs and outputs hold this layout's own belts.
The used planes are the complements in the box (tiles, lanes, tiles that are not clean). A beats B (whatever their
input and output rows in the box, up to the top/bottom mirror) when each used plane of A is a subset of B's and one is
proper (john's v5: what is really occupied no longer beats a cheaper layout).
Like-solves: layouts with the same used planes (up to the mirror), whatever their pieces and port rows. Within such a
group a layout is hidden ("same space") behind a shown one that costs no more gold and has at least as many empty tiles
(usable or not); ties go to fewer pieces, then outputs nearest to the input rows. Shown ones go cheapest first.
A solve is a dict with grid (rows of 2-char cells), ins and outs ([x, y, direction the items move])."""
DX = [(0, -1), (-1, 0), (0, 1), (1, 0)]
GOLD = {'B': 4, 'S': 10, 'I': 10, 'O': 10, 'T': 500}   # game data: gold to build each piece (T: storage)
REACH = 7                                              # tiles an underground hop can pass under
PORTS = False                                          # True: only layouts with the same port rows beat each other


def cells(s):
    return {(x, y): r[2 * x:2 * x + 2] for y, r in enumerate(s['grid']) for x in range(len(r) // 2)
            if r[2 * x:2 * x + 2] != '..'}


def accepts(c, d):
    return c[0] == 'B' and int(c[1]) != (d + 2) % 4 or c[0] in 'SIT' and int(c[1]) == d


def resources(s, flip=False):
    """(ports, (surface, under, spill)), the real planes; flip: of the top/bottom mirror image"""
    g = cells(s)
    H, W = len(s['grid']), len(s['grid'][0]) // 2
    ins, outs = [tuple(p) for p in s['ins']], {tuple(p) for p in s['outs']}
    if flip:
        f = lambda d: {0: 2, 2: 0}.get(d, d)
        g = {(x, H - 1 - y): c[0] + str(f(int(c[1]))) for (x, y), c in g.items()}
        ins, outs = [(x, H - 1 - y, f(d)) for x, y, d in ins], {(x, H - 1 - y, f(d)) for x, y, d in outs}
    under, spill = set(), set()
    for (x, y), c in g.items():
        d = int(c[1])
        if c[0] == 'I':
            t, q = [(x, y)], (x, y)
            while True:
                q = (q[0] + DX[d][0], q[1] + DX[d][1])
                t.append(q)
                if g.get(q) == 'O%d' % d:
                    under |= {(p, d) for p in t}
                    break
                if not (0 <= q[0] < W and 0 <= q[1] < H):
                    break
        if c[0] == 'S':
            for e in range(4):
                if e == (d + 2) % 4:
                    continue
                q = (x + DX[e][0], y + DX[e][1])
                if not ((x, y, e) in outs or q in g and accepts(g[q], e)) and q not in g:
                    spill.add(q)
    return (tuple(sorted(ins)), tuple(sorted(outs))), (frozenset(g), frozenset(under), frozenset(spill))


def real(s, flip=False):
    """(ports, (surface, under, surface | spill)): the real planes as compared"""
    p, (a, u, z) = resources(s, flip)
    return p if PORTS else 0, (a, u, a | z)


def used(s, flip=False):
    """(ports, or 0 when PORTS is off, (tiles not usable, lanes not usable, tiles not clean)) inside the box"""
    p, (surf, under, spill) = resources(s, flip)
    H, W = len(s['grid']), len(s['grid'][0]) // 2
    M = REACH + 2
    inside = lambda q: 0 <= q[0] < W and 0 <= q[1] < H
    port = {(x - DX[d][0], y - DX[d][1]) for x, y, d in p[0]} | {(x + DX[d][0], y + DX[d][1]) for x, y, d in p[1]}
    use = {(x, y) for x in range(-M, W + M) for y in range(-M, H + M) if not inside((x, y))} - port
    left = {(x, y) for x in range(W) for y in range(H)} - surf
    comps = []
    while left:                                    # empty regions: joined to the outside, or enclosed pockets
        st = [left.pop()]
        c, out = set(st), False
        while st:
            q = st.pop()
            for dx, dy in DX:
                r = (q[0] + dx, q[1] + dy)
                if r in left:
                    left.discard(r); c.add(r); st.append(r)
                elif r in use and not inside(r):
                    out = True
        if out:
            use |= c
        else:
            comps.append(c)

    def hops(A, B):
        """lanes of every hop from A to B (entrance fed from A, exit pushing into B)"""
        for e in A:
            for d, (dx, dy) in enumerate(DX):
                if (e[0] - dx, e[1] - dy) not in A or (e, d) in under:
                    continue
                t, q = [(e, d)], e
                for _ in range(REACH):
                    q = (q[0] + dx, q[1] + dy)
                    if (q, d) in under:
                        break
                    t.append((q, d))
                    if q in B and (q[0] + dx, q[1] + dy) in B:
                        yield t

    changed = True
    while changed and comps:                       # a pocket a hop can land in and leave from is usable
        changed = False
        for c in list(comps):
            if len(c) > 1 and next(hops(use, c), None) and next(hops(c, use), None):
                use |= c; comps.remove(c); changed = True
    lanes = set()
    near = {q for q in use if -M < q[0] < W + M - 1 and -M < q[1] < H + M - 1}
    for t in hops(near, near):
        lanes.update(z for z in t if inside(z[0]))
    box = {(x, y) for x in range(W) for y in range(H)}
    return p if PORTS else 0, (frozenset(box - use), frozenset({(q, d) for q in box for d in range(4)} - lanes),
                               frozenset(box - use) | spill)


def beats(a, b):
    """a, b: (ports, planes); a's planes are subsets of b's, one proper"""
    return a[0] == b[0] and all(p <= q for p, q in zip(a[1], b[1])) and a[1] != b[1]


def gold(s):
    return sum(GOLD[c[0]] for c in cells(s).values())


def _front(V):
    """the plane triples no other triple of V is a proper subset of"""
    f = []
    for a in sorted(V, key=lambda a: sum(map(len, a))):
        if not any(b[0] <= a[0] and b[1] <= a[1] and b[2] <= a[2] for b in f):
            f.append(a)
    return set(f)


def empty_tiles(s):
    """the tiles of the box with no piece, usable or not"""
    return sum(r[x:x + 2] == '..' for r in s['grid'] for x in range(0, len(r), 2))


class Score:
    """the space score (john's v5) of a list of solves: like-groups (each [shown, hidden...]), the beaten ones, and why
    one is beaten"""

    def __init__(self, solves):
        self.S = S = solves
        n = len(S)

        def rp(s, flip=False):
            p, (a, u, z) = resources(s, flip)
            return p, (a, u, a | z)
        Rr, Mr = [rp(s) for s in S], [rp(s, True) for s in S]
        g = [gold(s) for s in S]
        # exact prefilter, within the same real port rows (mirror included): really occupied planes a subset and no
        # more gold mean no less usable space and no fewer empty tiles; of equal real planes only the cheapest goes on
        by = {}
        for i in range(n):
            for r in (Rr[i], Mr[i]):
                d = by.setdefault(r[0], {})
                d[r[1]] = min(d.get(r[1], g[i]), g[i])
        front = {}
        for p, d in by.items():
            f = []
            for k, c in sorted(d.items(), key=lambda t: sum(map(len, t[0]))):
                if not any(b[0] <= k[0] and b[1] <= k[1] and b[2] <= k[2] and cb <= c for b, cb in f):
                    f.append((k, c))
            front[p] = set(f)
        cand = [i for i in range(n) if (Rr[i][1], g[i]) in front[Rr[i][0]]]
        self.memo = {}
        U = {i: (self.used(i, False)[1], self.used(i, True)[1]) for i in cand}
        F = _front({u for t in U.values() for u in t})
        norm = lambda A: min(tuple(tuple(sorted(p)) for p in a) for a in A)
        best = {}
        for i in cand:
            if U[i][0] in F:
                best.setdefault(norm(U[i]), []).append(i)
        # the layouts the prefilter set aside go back into the group of their usable planes, or are beaten
        self.beaten = []
        for i in range(n):
            if i in U:
                if U[i][0] not in F:
                    self.beaten.append(i)
                continue
            k = norm((self.used(i, False)[1], self.used(i, True)[1]))
            if k in best:
                best[k].append(i)
            else:
                self.beaten.append(i)
        emp = [empty_tiles(s) for s in S]

        def off(s):
            return abs(sum(p[1] for p in s['ins']) / len(s['ins']) - sum(p[1] for p in s['outs']) / len(s['outs']))
        key = lambda i: (g[i], len(cells(S[i])), off(S[i]), i)
        G = []
        for m in best.values():                    # same usable space: hidden behind a cheaper one with no fewer empty tiles
            sh = []
            for i in sorted(m, key=lambda i: (g[i], -emp[i]) + key(i)[1:]):
                c = next((q for q in sh if emp[q[0]] >= emp[i]), None)
                if c:
                    c.append(i)
                else:
                    sh.append([i])
            G += sh
        # the shown order, total and independent of the list order: gold, pieces (tiles used), off (how far the mean
        # output row is from the mean input row), then the grid rows as text, then the index (equal grids only)
        self.rank = lambda i: (g[i], len(cells(S[i])), off(S[i]), tuple(S[i]['grid']), i)
        self.G = sorted(G, key=lambda q: key(q[0]))
        self.kept = sorted(i for q in self.G for i in q)

    def used(self, i, flip):
        k = resources(self.S[i], flip)             # with the ports: the usable space depends on them
        if k not in self.memo:
            self.memo[k] = used(self.S[i], flip)
        return self.memo[k]

    def like_groups(self):
        """[shown, hidden...] groups, cheapest shown first: a hidden one has the same usable planes as its shown one,
        costs no less and has no more empty tiles"""
        return self.G

    def beaten_by(self, i):
        """(j, why, flip): a solve of a like-group whose usable planes (or its mirror image's) are a proper subset of
        solve i's, and the first plane where it is better"""
        why = ('less usable space', 'fewer usable underground lanes', 'spills')
        mine = self.used(i, False)[1]
        for j in self.kept:
            for f in (False, True):
                a = self.used(j, f)[1]
                if all(p <= q for p, q in zip(a, mine)) and a != mine:
                    return j, why[next(k for k in range(3) if a[k] != mine[k])], f
        raise ValueError('no kept solve beats solve %d' % i)


def planes(s):
    """(usable empty tiles, usable underground lanes (tile, direction), spill tiles) of one solve"""
    _, (nt, nl, _) = used(s)
    H, W = len(s['grid']), len(s['grid'][0]) // 2
    return W * H - len(nt), 4 * W * H - len(nl), len(resources(s)[1][2])
