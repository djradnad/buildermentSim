"""RESEARCH 18 SF-1: network-first finder. CP-SAT places the splitters of a GIVEN network, then a PathFinder-style
negotiated-congestion router lays the belts/undergrounds; every candidate is checked with the independent
common.exact_check (fractions). A heuristic: it never proves anything infeasible.

Usage: python3 sf1.py REPO NETS_JSON ID N W H IN_ROWS OUT_ROWS [--place-time S] [--placements K] [--rounds R]
                     [--seed S] [--out FILE]
  NETS_JSON: from netof.py (census contraction: k = splitter arities, arcs = (src, dst) with src ('I', i) / ('S', j)
  and dst ('S', j) / ('O', b)). Rows like 3,4,5,6,7. Inputs enter on the E edge moving W, outputs leave on W.

Model (game rules as in bmsolver.pieces):
  * splitter j: one tile, direction o; its back tile must be inside; arc e out of j leaves in a direction d != back.
    A splitter of arity k uses k of its 3 push directions; an unused direction may face the box edge, a
    non-accepting piece, or nothing. Direct links: A pushes straight into B's back (B faces d) with no belt.
  * every other arc is a net. Arcs into the same sink: one TRUNK runs to the sink (piece at B's back tile pushing
    o_B, or the output port tile pushing W); the others JOIN: they end by pushing into a belt of the same sink group
    from its back or side. Any join order gives the same contracted network and the same sink flow, and partial
    sums are <= the sink's flow <= 1 belt.
  * router moves: belt (any turn but back), underground I d ... O d with 1..7 reach and no same-direction I/O of any
    net strictly between, no piece pushing out of the box except the output trunks.
"""
import argparse, heapq, itertools, json, math, os, random, sys, time

ap = argparse.ArgumentParser()
for a in ('repo', 'nets', 'id'): ap.add_argument(a)
for a in ('n', 'W', 'H'): ap.add_argument(a, type=int)
ap.add_argument('inrows'); ap.add_argument('outrows')
ap.add_argument('--place-time', type=float, default=60); ap.add_argument('--placements', type=int, default=5)
ap.add_argument('--rounds', type=int, default=80); ap.add_argument('--seed', type=int, default=0)
ap.add_argument('--probe', default=None)
ap.add_argument('--lsearch', type=int, default=0, help='router-in-the-loop local search: number of moves')
ap.add_argument('--lstime', type=float, default=540, help='local search wall-clock limit (s)')
ap.add_argument('--lsrounds', type=int, default=60, help='router rounds per local-search evaluation')
ap.add_argument('--startplace', default=None, help='fixplace JSON to start the local search from (else a CP-SAT placement)')
ap.add_argument('--nmout', default=None, help='append near misses (score 1-2) as JSON lines; they are also printed as NEARMISS lines')
ap.add_argument('--piecepen', type=float, default=0, help='LS score += PIECEPEN * max(0, pieces demanded - W*H) (pieces demanded = splitters + all path tiles, overlaps counted per use)')
ap.add_argument('--nmcap', type=int, default=300, help='print/save at most this many near misses (score 1 always first: once the cap is hit only lower scores are kept)')
ap.add_argument('--squeeze', default=None, help='c:X or r:Y: delete column X / row Y of --startplace (its box is one larger)')
ap.add_argument('--debug', action='store_true'); ap.add_argument('--congest', action='store_true'); ap.add_argument('--feedback', action='store_true'); ap.add_argument('--prior', action='store_true'); ap.add_argument('--east', type=int, default=12); ap.add_argument('--spread', type=float, default=1.0); ap.add_argument('--fixplace', default=None); ap.add_argument('--refgrid', default=None, help='CATALOGUE:ID: splitters only on that layout\'s splitter tiles/directions'); ap.add_argument('--workers', type=int, default=2); ap.add_argument('--out', default=None)
A = ap.parse_args()
sys.path[:0] = [A.repo, os.path.join(A.repo, 'ownsolver', 'tests')]
from ortools.sat.python import cp_model
from common import balancer_window, exact_check

DX = {0: (0, -1), 1: (-1, 0), 2: (0, 1), 3: (1, 0)}
OPP = lambda d: (d + 2) % 4
W, H, n = A.W, A.H, A.n
INR = [int(v) for v in A.inrows.split(',')]; OUTR = [int(v) for v in A.outrows.split(',')]
net = json.load(open(A.nets))[A.id]
K = net['k']; S = len(K)
ARCS = [(tuple(a), tuple(b)) for a, b in net['arcs']]
CELLS = [(x, y) for y in range(H) for x in range(W)]
inside = lambda p: 0 <= p[0] < W and 0 <= p[1] < H
add = lambda p, d, k=1: (p[0] + k * DX[d][0], p[1] + k * DX[d][1])
rng = random.Random(A.seed)
win = balancer_window(n, n, W, H, INR, OUTR)
LOG = []
def log(*a):
    s = ' '.join(str(x) for x in a); LOG.append(s); print(s, flush=True)


# ---------------------------------------------------------------- placement (CP-SAT)
def place(seed, forbid=(), penal=None, nogoods=()):
    m = cp_model.CpModel()
    ain = {(i, r): m.NewBoolVar('') for i in range(n) for r in INR}     # port rows (ports interchangeable)
    aout = {(b, r): m.NewBoolVar('') for b in range(n) for r in OUTR}
    indeg = {}
    for a, b in ARCS: indeg[b] = indeg.get(b, 0) + 1
    fromin = {b[1]: a[1] for a, b in ARCS if a[0] == 'I' and b[0] == 'S' and indeg[b] == 1}
    z = {}; dinz = []
    for j in range(S):
        for c in CELLS:
            for o in range(4):
                if inside(add(c, OPP(o))):              # back tile inside
                    z[j, c, o] = m.NewBoolVar('')
                elif j in fromin and o == 1 and c[0] == W - 1 and c[1] in INR:   # direct: fed by the input port
                    z[j, c, o] = v = m.NewBoolVar(''); dinz.append((j, c, v))
                    m.Add(ain[fromin[j], c[1]] >= v)
        m.AddExactlyOne([v for (jj, c, o), v in z.items() if jj == j])
    cell = {(j, c): sum(z.get((j, c, o), 0) for o in range(4)) for j in range(S) for c in CELLS}
    ori = {(j, o): sum(z.get((j, c, o), 0) for c in CELLS) for j in range(S) for o in range(4)}
    X = {j: sum(z[j, c, o] * c[0] for (jj, c, o) in z if jj == j) for j in range(S)}
    Y = {j: sum(z[j, c, o] * c[1] for (jj, c, o) in z if jj == j) for j in range(S)}
    w = {}
    for e, (a, b) in enumerate(ARCS):
        if a[0] == 'S':
            j = a[1]
            for d in range(4):
                w[e, d] = m.NewBoolVar('')
                m.Add(w[e, d] + ori[j, OPP(d)] <= 1)
            m.AddExactlyOne([w[e, d] for d in range(4)])
    used = {}; doutz = []
    for j in range(S):
        for d in range(4):
            es = [w[e, d] for e, (a, b) in enumerate(ARCS) if a == ('S', j)]
            m.Add(sum(es) <= 1)
            used[j, d] = sum(es)
            for c in CELLS:                              # a used push tile is inside the box
                if not inside(add(c, d)):
                    if d == 1 and c[0] == 0 and c[1] in OUTR:   # direct into an output port (sole arc of that output)
                        ok_e = [e for e, (a, b) in enumerate(ARCS) if a == ('S', j) and b[0] == 'O' and indeg[b] == 1]
                        bad = [w[e, d] for e, (a, b) in enumerate(ARCS) if a == ('S', j) and e not in ok_e]
                        m.Add(sum(bad) + cell[j, c] <= 1)
                        for e in ok_e:
                            v = m.NewBoolVar(''); doutz.append((e, c, v))
                            m.Add(v <= w[e, d]); m.Add(v <= cell[j, c]); m.Add(v >= w[e, d] + cell[j, c] - 1)
                            m.Add(aout[ARCS[e][1][1], c[1]] >= v)
                    else:
                        m.Add(sum(es) + cell[j, c] <= 1)
    for i in range(n):
        m.AddExactlyOne([ain[i, r] for r in INR]); m.AddExactlyOne([ain[r2, INR[i]] for r2 in range(n)])
        m.AddExactlyOne([aout[i, r] for r in OUTR]); m.AddExactlyOne([aout[r2, OUTR[i]] for r2 in range(n)])
    # footprint tiles
    pin = {}
    for j in range(S):
        for d in range(4):
            for t in CELLS:
                src = add(t, OPP(d))
                if inside(src) and not isinstance(used[j, d], int):
                    v = m.NewBoolVar(''); pin[j, t, d] = v
                    m.Add(v <= cell[j, src]); m.Add(v <= used[j, d]); m.Add(v >= cell[j, src] + used[j, d] - 1)
    back = {(j, t): sum(z.get((j, add(t, o), o), 0) for o in range(4) if inside(add(t, o))) for j in range(S) for t in CELLS}
    # pins of arcs into the SAME sink may share a tile (that tile is a merge belt): count each sink group once
    gpin = {}
    for e, (a, b) in enumerate(ARCS):
        if a[0] != 'S': continue
        for t in CELLS:
            for d in range(4):
                src = add(t, OPP(d))
                if inside(src) and (a[1], t, d) in pin:
                    v = m.NewBoolVar(''); m.Add(v <= w[e, d]); m.Add(v <= cell[a[1], src]); m.Add(v >= w[e, d] + cell[a[1], src] - 1)
                    gpin.setdefault((b, t), []).append(v)
    gy = {}
    for (b, t), vs in gpin.items():
        y = m.NewBoolVar('')
        for v in vs: m.Add(y >= v)
        m.Add(y <= sum(vs))
        gy.setdefault(t, []).append(y)
    # direct splitter -> splitter arcs
    direct, dA, dB = {}, {}, {}
    portdirect = {}
    for (j, c, v) in dinz: portdirect.setdefault(c, []).append(v)
    for (e, c, v) in doutz: portdirect.setdefault(c, []).append(v)
    for e, (a, b) in enumerate(ARCS):
        if a[0] == 'S' and b[0] == 'S' and a[1] != b[1] and indeg[b] == 1:
            v = m.NewBoolVar(''); direct[e] = v
            A_, B_ = a[1], b[1]
            m.Add(X[B_] == X[A_] + sum(w[e, d] * DX[d][0] for d in range(4))).OnlyEnforceIf(v)
            m.Add(Y[B_] == Y[A_] + sum(w[e, d] * DX[d][1] for d in range(4))).OnlyEnforceIf(v)
            for d in range(4):
                m.Add(ori[B_, d] >= w[e, d]).OnlyEnforceIf(v)
            for t in CELLS:
                p = m.NewBoolVar(''); q = m.NewBoolVar('')
                m.Add(p <= v); m.Add(p <= cell[A_, t]); m.Add(p >= v + cell[A_, t] - 1)
                m.Add(q <= v); m.Add(q <= cell[B_, t]); m.Add(q >= v + cell[B_, t] - 1)
                dA[e, t] = p; dB[e, t] = q
    # one-tile routes: A's push tile is B's back tile (arc A->B), an input port tile is the back tile of the
    # splitter that input feeds, or A's push tile is the output port tile of arc A->output
    one = {}
    for e, (a, b) in enumerate(ARCS):
        for t in CELLS:
            if a[0] == 'S' and b[0] == 'S' and a[1] != b[1]:
                for d in range(4):
                    src = add(t, OPP(d))
                    if not inside(src): continue
                    v = m.NewBoolVar(''); m.Add(v <= w[e, d]); m.Add(v <= cell[a[1], src]); m.Add(v <= back[b[1], t])
                    one.setdefault(t, []).append(v)
            if a[0] == 'I' and b[0] == 'S' and t[0] == W - 1 and t[1] in INR:
                v = m.NewBoolVar(''); m.Add(v <= back[b[1], t]); m.Add(v <= ain[a[1], t[1]])
                one.setdefault(t, []).append(v)
            if a[0] == 'S' and b[0] == 'O' and t[0] == 0 and t[1] in OUTR:
                for d in range(4):
                    src = add(t, OPP(d))
                    if not inside(src) or d == 3: continue
                    v = m.NewBoolVar(''); m.Add(v <= w[e, d]); m.Add(v <= cell[a[1], src]); m.Add(v <= aout[b[1], t[1]])
                    one.setdefault(t, []).append(v)
    for t in CELLS:
        port = 1 if (t[0] == W - 1 and t[1] in INR) or (t[0] == 0 and t[1] in OUTR) else 0
        tot = sum(cell[j, t] for j in range(S)) + sum(back[j, t] for j in range(S)) + \
            sum(gy.get(t, [])) + port
        allow = sum(dA[e, tt] + dB[e, tt] for (e, tt) in dA if tt == t) + sum(portdirect.get(t, [])) + sum(one.get(t, []))
        m.Add(tot <= 1 + allow)
    # cost: Manhattan length of every non-direct arc
    cost = []; cross = {}
    for e, (a, b) in enumerate(ARCS):
        if a[0] == 'I':
            sx, sy = W - 1, sum(ain[a[1], r] * r for r in INR)
        else:
            j = a[1]
            sx = X[j] + sum(w[e, d] * DX[d][0] for d in range(4)); sy = Y[j] + sum(w[e, d] * DX[d][1] for d in range(4))
        if b[0] == 'O':
            tx, ty = 0, sum(aout[b[1], r] * r for r in OUTR)
        else:
            jb = b[1]
            tx = sum(z[jb, c, o] * (c[0] - DX[o][0]) for (jj, c, o) in z if jj == jb)
            ty = sum(z[jb, c, o] * (c[1] - DX[o][1]) for (jj, c, o) in z if jj == jb)
        ax = m.NewIntVar(0, W, ''); ay = m.NewIntVar(0, H, '')
        m.AddAbsEquality(ax, sx - tx); m.AddAbsEquality(ay, sy - ty)
        if A.congest:
            SX = m.NewIntVar(-1, W, ''); TX = m.NewIntVar(-1, W, ''); m.Add(SX == sx); m.Add(TX == tx)
            SY = m.NewIntVar(-1, H, ''); TY = m.NewIntVar(-1, H, ''); m.Add(SY == sy); m.Add(TY == ty)
            for (U, V, n_, key) in ((SX, TX, W, 'v'), (SY, TY, H, 'h')):
                lo = m.NewIntVar(-1, n_, ''); hi = m.NewIntVar(-1, n_, '')
                m.AddMinEquality(lo, [U, V]); m.AddMaxEquality(hi, [U, V])
                for c in range(n_ - 1):
                    q1 = m.NewBoolVar(''); q2 = m.NewBoolVar(''); bb = m.NewBoolVar('')
                    m.Add(lo <= c).OnlyEnforceIf(q1); m.Add(lo >= c + 1).OnlyEnforceIf(q1.Not())
                    m.Add(hi >= c + 1).OnlyEnforceIf(q2); m.Add(hi <= c).OnlyEnforceIf(q2.Not())
                    m.Add(bb >= q1 + q2 - 1)
                    cross.setdefault((key, c), []).append(bb)
            east = m.NewIntVar(0, W + 1, ''); m.Add(east >= TX - SX); cost.append(A.east * east)
        wt = rng.randint(8, 12)
        cost.append(wt * (ax + ay))
        if e in direct: cost.append(-wt * direct[e])
    # a splitter whose unused side faces another splitter's side is fine; nothing more here
    if A.refgrid:
        catf, rid = A.refgrid.rsplit(':', 1)
        x = next(d for d in json.load(open(catf))['designs'] if d['id'] == rid)
        ref = set()
        for yy, r in enumerate(x['grid']):
            for i in range(0, len(r), 2):
                if r[i] == 'S': ref.add(((i // 2, yy), int(r[i + 1])))
        for (j, c, o), v in z.items():
            if (c, o) not in ref: m.Add(v == 0)
        for (c, o) in ref: m.Add(sum(z.get((j, c, o), 0) for j in range(S)) <= 1)
    if A.congest:                                        # soft cut capacity: a column cut holds about H links
        for (key, c), bs in cross.items():
            cap = H if key == 'v' else W
            ov = m.NewIntVar(0, len(bs), ''); m.Add(ov >= sum(bs) - cap); cost.append(40 * ov)
            cost.append(2 * sum(bs))
        for j in range(S): cost.append(4 * (1 - ori[j, 1]))   # prior: splitters face the flow (west)
        span = max(1, int(A.spread * W / max(1, S)))            # local density: few splitters per column window
        for x0 in range(W):
            cs = sum(cell[j, (x, y)] for j in range(S) for x in range(x0, min(W, x0 + span)) for y in range(H))
            ov = m.NewIntVar(0, S, ''); m.Add(ov >= cs - (1 if H <= 3 else (H + 1) // 2)); cost.append(20 * ov)
    for prev in forbid:                                  # diversify: not the same splitter cells again
        m.AddBoolOr([z[k].Not() for k in prev if k in z])
    if penal:                                            # feedback: tiles the router could not clear cost more
        for t, wt in penal.items():
            if inside(t):
                foot = [cell[j, t] for j in range(S)] + [back[j, t] for j in range(S)] + gy.get(t, [])
                cost.append(int(round(wt)) * sum(foot))
    for ng in nogoods:                                   # feedback: a failed (cell, direction, side-to-arc) set
        lits = [z[k].Not() for k in ng['z'] if k in z] + [w[k].Not() for k in ng['w'] if k in w]
        if lits: m.AddBoolOr(lits)
    if A.prior:                                          # record-derived priors (8jyy9y, 20rn7v, 9bfnha style)
        for j in range(S):
            for c in CELLS:
                if c[1] in (0, H - 1) and K[j] == 3:     # 3-way splitters off the edge rows
                    cost.append(15 * cell[j, c])
        for e, (a, b) in enumerate(ARCS):                # side outputs feed straight into a sink group pin (merge pins)
            if a[0] == 'S' and b[0] == 'O': cost.append(2 * w[e, 1])
    m.Minimize(sum(cost))
    sv = cp_model.CpSolver(); sv.parameters.max_time_in_seconds = A.place_time
    sv.parameters.num_workers = A.workers; sv.parameters.random_seed = seed
    st = sv.Solve(m)
    if st not in (cp_model.OPTIMAL, cp_model.FEASIBLE):
        return None, sv.StatusName(st)
    P = {}
    for (j, c, o), v in z.items():
        if sv.Value(v): P[j] = (c, o)
    D = {e: d for (e, d), v in w.items() if sv.Value(v)}
    inrow = {i: r for (i, r), v in ain.items() if sv.Value(v)}
    outrow = {b: r for (b, r), v in aout.items() if sv.Value(v)}
    dirs = {e for e, v in direct.items() if sv.Value(v)}
    dirs |= {e for (e, c, v) in doutz if sv.Value(v)}
    for (j, c, v) in dinz:
        if sv.Value(v): dirs |= {e for e, (a, b) in enumerate(ARCS) if b == ('S', j) and a[0] == 'I'}
    return dict(P=P, D=D, inrow=inrow, outrow=outrow, direct=dirs, cost=sv.ObjectiveValue(), status=sv.StatusName(st)), None


# ---------------------------------------------------------------- routing (negotiated congestion)
def route(pl, rounds):
    """Negotiated-congestion routing (PathFinder). Tunnel rule = the game's: an entrance I d pairs with the FIRST
    exit O d 1..7 tiles ahead. So: no exit O d strictly between a new I and its exit; no other entrance I d strictly
    between (it would pair with the new exit) unless it already pairs with that same exit in the same sink group; the
    new exit may not sit strictly inside another entrance's span (it would steal it). A tunnel MERGE is a new entrance
    whose first exit ahead is an existing exit of the same sink group. Same-direction nesting is impossible in the
    game (the outer entrance would pair with the inner exit), so it is not offered."""
    P, D = pl['P'], pl['D']
    spl_tiles = {c: (j, o) for j, (c, o) in P.items()}
    reserved = {}
    nets, groups = [], {}
    for e, (a, b) in enumerate(ARCS):
        if e in pl['direct']: continue
        if a[0] == 'I':
            st, ad = (W - 1, pl['inrow'][a[1]]), 1
        else:
            c, o = P[a[1]]; d = D[e]; st, ad = add(c, d), d
        groups.setdefault(b, []).append(len(nets))
        nets.append(dict(e=e, start=st, arr=ad, sink=b))
    for b, ids in groups.items():
        if b[0] == 'S':
            c, o = P[b[1]]; goal = (add(c, OPP(o)), o)
        else:
            goal = ((0, pl['outrow'][b[1]]), 1)
        for i in ids:
            nets[i]['goal'] = goal; nets[i]['trunk'] = False
            reserved.setdefault(goal[0], set()).add(i)
    for i, nt in enumerate(nets):
        reserved.setdefault(nt['start'], set()).update(groups[nt['sink']])
    noacc = {}
    for j, (c, o) in P.items():
        usedd = {D[e] for e, (a, b) in enumerate(ARCS) if a == ('S', j)}
        for d in (o, (o + 1) % 4, (o + 3) % 4):
            if d not in usedd and inside(add(c, d)):
                noacc.setdefault(add(c, d), set()).add(d)
    for t, ds in noacc.items():
        if t in spl_tiles and spl_tiles[t][1] in ds: return None, 'unused side faces a splitter back'
    hist, paths = {}, {}
    def piece_ok(t, code):
        if t in spl_tiles: return False
        if t in noacc:
            k, o = code[0], int(code[1])
            if k == 'B': return False                    # would accept the spill, or push into the splitter's side
            if k == 'I' and o in noacc[t]: return False
        return True
    def along(t, a):                                     # position of t on its line in direction a
        return t[0] * DX[a][0] + t[1] * DX[a][1]
    def same_line(p, q, a):
        return (p[1] == q[1]) if a in (1, 3) else (p[0] == q[0])
    def astar(i, pres):
        nt = nets[i]; grp = set(groups[nt['sink']])
        oc, pc = {}, {}                                  # occupancy and pieces of the other nets
        for k, pth in paths.items():
            if k == i: continue
            for t, c in pth.items():
                oc[t] = oc.get(t, 0) + 1; pc.setdefault(t, []).append((c, k))
        exits = {}; ents = {}
        for t, lst in pc.items():
            for c, k in lst:
                if c[0] == 'O': exits.setdefault(int(c[1]), []).append((t, k))
                if c[0] == 'I': ents.setdefault(int(c[1]), []).append((t, k))
        def first_exit(t, a):
            best = None
            for q, k in exits.get(a, ()):
                if same_line(t, q, a):
                    dd = along(q, a) - along(t, a)
                    if 1 <= dd <= 7 and (best is None or dd < best[0]): best = (dd, q, k)
            return best
        spans = []                                       # other entrances and the exit they pair with now
        for a in ents:
            for t, k in ents[a]:
                fe = first_exit(t, a)
                if fe: spans.append((a, t, fe[1], k))
        group_belts, group_exits = {}, {}
        if not nt['trunk']:
            for k in grp:
                if k != i and k in paths:
                    for t, c in paths[k].items():
                        if c[0] == 'B': group_belts[t] = int(c[1])
                        if c[0] == 'O': group_exits[t] = int(c[1])
            gp = {}                                       # only join tiles whose flow reaches the group's goal (no cycles)
            for k in grp:
                if k != i and k in paths: gp.update(paths[k])
            g_t, g_d = nt['goal']; okt = {}
            def reaches(t0):
                seen = []; t = t0
                while True:
                    if t in okt: r = okt[t]; break
                    if t in seen or t not in gp: r = False; break
                    seen.append(t); c = gp[t]; d = int(c[1])
                    if t == g_t and d == g_d: r = True; break
                    if c[0] == 'I':
                        nx = None
                        for kk in range(1, 8):
                            q = add(t, d, kk)
                            if gp.get(q) == 'O%d' % d: nx = q; break
                        if nx is None: r = False; break
                        t = nx
                    else: t = add(t, d)
                for q in seen: okt[q] = r
                return r
            group_belts = {t: d for t, d in group_belts.items() if reaches(t)}
            group_exits = {t: d for t, d in group_exits.items() if reaches(t)}
            if not group_belts and not group_exits: return None
        if not nt['trunk'] and nt['start'] in group_belts and group_belts[nt['start']] != OPP(nt['arr']):
            return {}                                    # its push tile is already a belt of its group: joined
        targets = list(group_belts) + list(group_exits)
        def tcost(t):
            r = reserved.get(t)
            o_ = oc.get(t, 0) + (1 if r is not None and i not in r else 0)
            return (1 + hist.get(t, 0)) * (1 + pres * o_)
        def h(t):
            if nt['trunk']:
                g = nt['goal'][0]; return abs(t[0] - g[0]) + abs(t[1] - g[1])
            return max(0, min(abs(t[0] - g[0]) + abs(t[1] - g[1]) for g in targets) - 1)
        def tunnel_ok(t, ex, a, merge):
            lo, hi = along(t, a), along(ex, a)
            for q, k in exits.get(a, ()):
                if same_line(t, q, a) and lo < along(q, a) < hi: return False
            for q, k in ents.get(a, ()):
                if same_line(t, q, a) and lo < along(q, a) < hi:
                    fe = first_exit(q, a)
                    if k in grp and (fe is None or fe[1] == ex): continue   # same-group entrance: it merges into ex
                    if not (merge and fe and fe[1] == ex and k in grp): return False
            if not merge:
                for (aa, ti, to, k) in spans:
                    if aa == a and same_line(ti, ex, a) and along(ti, a) < hi < along(to, a): return False
            return True
        multi = len(grp) > 1
        start = (nt['start'], nt['arr'])
        pq = [(h(nt['start']), 0.0, start)]
        best = {start: 0.0}; prev = {}
        def push(ns, gg, s, code):
            if gg < best.get(ns, 1e18):
                best[ns] = gg; prev[ns] = (s, code); heapq.heappush(pq, (gg + h(ns[0]), gg, ns))
        END = ((-1, -1), -1)                             # goal is reached when END is POPPED (least cost), not when generated
        def finish(gg, s, code):
            if gg < best.get(END, 1e18):
                best[END] = gg; prev['END'] = (s, code); heapq.heappush(pq, (gg, gg, END))
        while pq:
            f, g, s = heapq.heappop(pq)
            if g > best.get(s, 1e18): continue
            if s == END: return build(prev)
            t, a = s
            for o in range(4):
                if o == OPP(a): continue
                code = 'B%d' % o
                if not piece_ok(t, code): continue
                nxt = add(t, o)
                gg = g + tcost(t) + (0.05 if o != a else 0)
                if nt['trunk'] and (t, o) == nt['goal']:
                    finish(gg, s, {t: code}); continue
                if not nt['trunk'] and nxt in group_belts and group_belts[nxt] != OPP(o):
                    finish(gg, s, {t: code}); continue
                if not inside(nxt) or nxt in spl_tiles: continue
                push((nxt, o), gg, s, {t: code})
            if not piece_ok(t, 'I%d' % a): continue
            for k in range(1, 8):
                ex = add(t, a, k)
                if not inside(ex): break
                if not nt['trunk'] and group_exits.get(ex) == a and tunnel_ok(t, ex, a, True):
                    finish(g + tcost(t) + 0.9 * (k - 1) + 0.5, s, {t: 'I%d' % a}); continue   # tunnel merge into the group
                if ex in spl_tiles or not piece_ok(ex, 'O%d' % a) or not tunnel_ok(t, ex, a, False): continue
                gg = g + tcost(t) + tcost(ex) + 0.9 * (k - 1) + 0.5
                code = {t: 'I%d' % a, ex: 'O%d' % a}
                nxt = add(ex, a)
                if nt['trunk'] and (ex, a) == nt['goal']:
                    finish(gg, s, code); continue
                if not nt['trunk'] and nxt in group_belts and group_belts[nxt] != OPP(a):
                    finish(gg, s, code); continue
                if not inside(nxt) or nxt in spl_tiles: continue
                push((nxt, a), gg, s, code)
        return None
    def build(prev):
        out = {}; s = 'END'
        while s in prev:
            s, code = prev[s]
            for t, c in code.items():
                if t in out: return None
                out[t] = c
        return out
    over, failed = [], []; trunk_of = {}; trouble = set()
    for it in range(rounds):
        pres = 0.5 * (1.3 ** min(it, 40))
        failed = []; heads, rest = [], []
        for b, ids in groups.items():                    # keep each group's trunk; re-pick it only for a group in trouble
            if b not in trunk_of or (b in trouble and rng.random() < 0.3):
                trunk_of[b] = rng.choice(ids) if it else ids[0]
            heads.append(trunk_of[b]); rest += [i for i in ids if i != trunk_of[b]]
            for i in ids: nets[i]['trunk'] = (i == trunk_of[b])
        rng.shuffle(heads); rng.shuffle(rest)
        for i in heads + rest:
            paths.pop(i, None)
            p = astar(i, pres)
            if p is None: failed.append(i); continue
            paths[i] = p
        oc = {}
        for k, pth in paths.items():
            for t in pth: oc[t] = oc.get(t, 0) + 1
        over = {t for t, v in oc.items() if v > 1}
        for k, pth in paths.items():
            for t in pth:
                r = reserved.get(t)
                if r is not None and k not in r: over.add(t)
        for t in over: hist[t] = hist.get(t, 0) + 0.5
        trouble = {nets[i]['sink'] for i in failed} | {nets[k]['sink'] for k, pth in paths.items() if any(t in over for t in pth)}
        for i in failed:                                 # a failed net raises the price of what its group crowds
            for k in groups[nets[i]['sink']]:
                for t in paths.get(k, {}): hist[t] = hist.get(t, 0) + 0.1
        if not over and not failed:
            grid = {c: 'S%d' % o for j, (c, o) in P.items()}
            for pth in paths.values(): grid.update(pth)
            return grid, 'routed in %d rounds' % (it + 1)
        if it % 20 == 19: log('   round', it + 1, 'overused', len(over), 'failed', len(failed))
        if A.debug and it >= rounds - 8: log('   r', it, 'over', sorted(over), 'trunks', sorted(trunk_of.values()), {k: ''.join(sorted(c for c in v.values())) for k, v in paths.items() if any(t in over for t in v)})
    if A.debug:
        log('   P', P, 'D', D, 'in', pl['inrow'], 'out', pl['outrow'])
        log('   over', sorted(over))
        g_ = {c: 'S%d' % o for j, (c, o) in P.items()}
        for k_, pth in paths.items():
            for t_, c_ in pth.items(): g_[t_] = (g_[t_] + '*') if t_ in g_ else c_
        for y_ in range(H): log('   ', ' '.join(g_.get((x_, y_), '..').ljust(3) for x_ in range(W)))
        for k_, pth in sorted(paths.items()): log('   net', k_, nets[k_]['e'], ARCS[nets[k_]['e']], 'trunk' if nets[k_]['trunk'] else '', sorted(pth.items()))
        if A.probe:
            exec(open(A.probe).read(), {'paths': paths, 'astar': astar, 'nets': nets, 'log': log, 'hist': hist, 'trunk_of': trunk_of, 'groups': groups})
        for i in sorted({k for k, pth in paths.items() if any(t in over for t in pth)}):
            keep = dict(paths); hk = dict(hist)
            for k in list(paths):
                if k not in groups[nets[i]['sink']] or k == i: paths.pop(k)
            hist.clear()
            log('   over-net', i, 'alone:', astar(i, 0.0))
            paths.clear(); paths.update(keep); hist.update(hk)
        for i in failed:
            log('   failed net', i, nets[i])
            keep = dict(paths); paths.clear(); hist.clear()
            for k in groups[nets[i]['sink']]:
                if k in keep and k != i: paths[k] = keep[k]
            r = astar(i, 0.0)
            log('     alone (only its group routed):', 'routable' if r is not None else 'NOT routable', r)
            paths.clear(); paths.update(keep)
    LASTFAIL.clear()
    LASTFAIL['over'] = set(over)
    LASTFAIL['nfail'] = len(failed)
    LASTFAIL['paths'] = {k: dict(pth) for k, pth in paths.items()}
    LASTFAIL['spl'] = {c: 'S%d' % o for j, (c, o) in P.items()}
    bad_nets = set(failed) | {k for k, pth in paths.items() if any(t in over for t in pth)}
    LASTFAIL['tiles'] = set(over) | {nets[i]['start'] for i in failed} | {nets[i]['goal'][0] for i in failed}
    js = set()
    for i in bad_nets:
        a, b = ARCS[nets[i]['e']]
        if a[0] == 'S': js.add(a[1])
        if b[0] == 'S': js.add(b[1])
    LASTFAIL['splitters'] = js
    return None, 'no legal routing after %d rounds (overused %d, failed %d)' % (rounds, len(over), len(failed))

t0 = time.time()
log('SF-1', A.id, 'network s=%d arcs=%d box %dx%d in%s out%s' % (S, len(ARCS), W, H, INR, OUTR))
found = None; tried = []
LASTFAIL = {}; penal = {}; nogoods = []

# ---------------------------------------------------------------- router-in-the-loop local search (RESEARCH 18.J)
OUTS = {j: [e for e, (a, b) in enumerate(ARCS) if a == ('S', j)] for j in range(S)}
INS = {j: [e for e, (a, b) in enumerate(ARCS) if b == ('S', j)] for j in range(S)}
def recompute_direct(pl, count=False):
    """direct arcs implied by the cells: S pushes straight into S's back, S at x=0 pushing W on its output row (sole arc
    of that output), the input port tile being a W-facing splitter. Illegal placement: None (or, with count=True, the
    number of violations, used as a repair score)."""
    P, D = pl['P'], pl['D']; cells = {}
    bad = 0
    for j, (c, o) in P.items():
        if c in cells: bad += 1
        cells[c] = j
        if not inside(c): bad += 1
        ds = [D[e] for e in OUTS[j]]
        if len(set(ds)) < len(ds) or OPP(o) in ds: bad += 1
    dr = set()
    for e, (a, b) in enumerate(ARCS):
        if a[0] == 'S':
            c, o = P[a[1]]; st = add(c, D[e])
            if b[0] == 'S':
                c2, o2 = P[b[1]]
                if st == c2:
                    if D[e] == o2: dr.add(e); continue
                    bad += 1; continue
            else:
                if not inside(st) and D[e] == 1 and st[1] == pl['outrow'][b[1]] and \
                        sum(1 for bb in ARCS if bb[1] == b) == 1: dr.add(e); continue
            if not inside(st) or st in cells: bad += 1
        else:
            r = pl['inrow'][a[1]]; t = (W - 1, r)
            if t in cells:
                j = cells[t]
                if b == ('S', j) and P[j][1] == 1 and len(INS[j]) == 1: dr.add(e); continue
                bad += 1
    for j, (c, o) in P.items():
        bk = add(c, OPP(o)); need = [e for e in INS[j] if e not in dr]
        if need and (not inside(bk) or bk in cells): bad += 1
    for b in range(n):
        t = (0, pl['outrow'][b])
        if t in cells and not any(e in dr for e, (a, bb) in enumerate(ARCS) if bb == ('O', b)): bad += 1
    if count: return bad
    if bad: return None
    pl['direct'] = dr
    return pl
def ls_eval(pl):
    nb = recompute_direct(pl, count=True)
    if nb: return None, 1000 + 10 * nb, 'illegal placement (%d violations)' % nb
    pl = recompute_direct(pl)
    grid, why = route(pl, A.lsrounds)
    if grid is not None:
        ok, reason = exact_check(win, grid)
        return grid, (0 if ok else 0.5), reason
    if why.startswith('unused side') or not LASTFAIL: return None, 1e9, why
    def demand_pen():
        dem = len(LASTFAIL['spl']) + sum(len(p_) for p_ in LASTFAIL['paths'].values())
        return A.piecepen * max(0, dem - W * H)
    sc = len(LASTFAIL['over']) + 3 * LASTFAIL['nfail'] + demand_pen()
    if sc <= 2:                                          # near miss: give the router more rounds before scoring
        grid, why = route(pl, 5 * A.lsrounds)
        if grid is not None:
            ok, reason = exact_check(win, grid)
            return grid, (0 if ok else 0.5), reason
        sc = len(LASTFAIL['over']) + 3 * LASTFAIL['nfail'] + demand_pen()
        if sc <= 2: ls_nearmiss(pl, sc)
    return None, sc, why
NM_SEEN = set()
def ls_nearmiss(pl, sc):
    """A near miss: the splitters plus every routed path; a tile used twice keeps all its codes (a list). 'bad' = the
    overused tiles and the start/goal tiles of failed nets: the repair window is built around them (nmrepair.py)."""
    g = {}
    for t, c in LASTFAIL['spl'].items(): g.setdefault(t, []).append(c)
    for k, pth in LASTFAIL['paths'].items():
        for t, c in pth.items(): g.setdefault(t, []).append(c)
    key = tuple(sorted((t, tuple(sorted(v))) for t, v in g.items()))
    if key in NM_SEEN: return
    if len(NM_SEEN) >= A.nmcap and sc >= 2: return
    if len(NM_SEEN) >= 2 * A.nmcap: return
    NM_SEEN.add(key)
    rec = dict(id=A.id, n=n, W=W, H=H, inrows=INR, outrows=OUTR, score=sc, seed=A.seed, squeeze=A.squeeze,
               place=dict(P={j: [list(c), o] for j, (c, o) in pl['P'].items()}, D=pl['D'], inrow=pl['inrow'],
                          outrow=pl['outrow'], direct=sorted(pl['direct'])),
               grid=[[t[0], t[1], v[0] if len(v) == 1 else v] for t, v in sorted(g.items())],
               bad=sorted([list(t) for t in LASTFAIL['tiles']]),
               demand=len(LASTFAIL['spl']) + sum(len(p_) for p_ in LASTFAIL['paths'].values()))
    js = json.dumps(rec)
    print('NEARMISS', js, flush=True)
    if A.nmout:
        with open(A.nmout, 'a') as f: f.write(js + '\n')
def ls_copy(pl):
    return dict(P=dict(pl['P']), D=dict(pl['D']), inrow=dict(pl['inrow']), outrow=dict(pl['outrow']), direct=set())
def ls_move(pl, focus):
    q = ls_copy(pl); kind = rng.random()
    js = list(focus) if focus and rng.random() < 0.7 else list(range(S))
    j = rng.choice(js); c, o = q['P'][j]
    if kind < 0.40:                                      # step one tile (keeps direction and sides)
        d = rng.randrange(4); q['P'][j] = (add(c, d), o)
    elif kind < 0.55:                                    # jump up to 3 tiles
        q['P'][j] = ((c[0] + rng.randint(-3, 3), c[1] + rng.randint(-3, 3)), o)
    elif kind < 0.70:                                    # rotate with its sides
        r = rng.randint(1, 3); q['P'][j] = (c, (o + r) % 4)
        for e in OUTS[j]: q['D'][e] = (q['D'][e] + r) % 4
    elif kind < 0.85 and OUTS[j]:                        # re-assign one arc's side (swap if taken)
        e = rng.choice(OUTS[j]); nd = rng.choice([d for d in (o, (o + 1) % 4, (o + 3) % 4) if d != q['D'][e]])
        for f in OUTS[j]:
            if q['D'][f] == nd: q['D'][f] = q['D'][e]
        q['D'][e] = nd
    elif kind < 0.93:                                    # swap two splitters' cells (same arity keeps sides sane)
        k = rng.randrange(S)
        if k != j:
            (ck, ok_), (cj, oj) = q['P'][k], q['P'][j]
            q['P'][j] = (ck, oj); q['P'][k] = (cj, ok_)
    else:                                                # swap two port rows (inputs or outputs)
        key = rng.choice(['inrow', 'outrow']); a_, b_ = rng.sample(range(n), 2)
        q[key][a_], q[key][b_] = q[key][b_], q[key][a_]
    return q
def ls_squeeze(fp, spec):
    kind, v = spec.split(':'); v = int(v)
    def f(c, up):
        x, y = c
        if kind == 'c': return ((x - 1 if x > v or (x == v and up) else x), y)
        return (x, (y - 1 if y > v or (y == v and up) else y))
    P = {}
    for j, (c, o) in fp['P'].items():
        c2 = f(c, True)
        if c2 in [p for p, _ in P.values()] or not inside(c2): c2 = f(c, False)
        P[j] = (c2, o)
    def rows(m, allowed):
        out = {}
        for i, r in m.items():
            r2 = r if kind == 'c' else (r - 1 if r > v else r)
            out[i] = r2
        bad = [i for i in out if out[i] not in allowed or list(out.values()).count(out[i]) > 1]
        free = [r for r in allowed if r not in [out[i] for i in out if i not in bad]]
        for i in bad: out[i] = free.pop(0)
        return out
    return dict(P=P, D=dict(fp['D']), inrow=rows(fp['inrow'], INR), outrow=rows(fp['outrow'], OUTR), direct=set())
def ls_load(fn):
    fp = json.load(open(fn))
    return dict(P={int(j): (tuple(c), o) for j, (c, o) in fp['P'].items()}, D={int(e): d for e, d in fp['D'].items()},
                inrow={int(i): r for i, r in fp['inrow'].items()}, outrow={int(b): r for b, r in fp['outrow'].items()},
                direct=set())
if A.lsearch:
    t0 = time.time()
    if A.startplace:
        cur = ls_load(A.startplace)
        if A.squeeze: cur = ls_squeeze(cur, A.squeeze)
        log('LS start from', A.startplace, 'squeeze', A.squeeze, 'box', W, H)
    else:
        cur, why = place(A.seed * 100)
        log('LS start from CP-SAT placement', why or '', 'box', W, H)
        cur = ls_copy(cur)
    grid, sc, why = ls_eval(ls_copy(cur)); best = sc
    focus = set(LASTFAIL.get('splitters', ()))
    log('LS step 0 score', sc, why, '%.0fs' % (time.time() - t0))
    found = None; step = 0; Tmp = 1.0
    while step < A.lsearch and time.time() - t0 < A.lstime:
        if sc == 0: break
        step += 1
        q = ls_move(cur, focus)
        g2, s2, why2 = ls_eval(ls_copy(q))
        if s2 <= sc or rng.random() < math.exp(-(s2 - sc) / Tmp):
            cur, sc, grid, why = q, s2, g2, why2
            if s2 > 0: focus = set(LASTFAIL.get('splitters', ())) or focus
            if sc < best: best = sc; log('LS step', step, 'score', sc, why, '%.0fs' % (time.time() - t0))
        Tmp = max(0.15, Tmp * 0.995)
    log('LS end step', step, 'score', sc, '%.0fs' % (time.time() - t0))
    if sc == 0:
        rows = [''.join(grid.get((x, y), '..') for x in range(W)) for y in range(H)]
        for r in rows: log('   ', r)
        found = rows
        fpo = dict(P={j: [list(c), o] for j, (c, o) in cur['P'].items()}, D=cur['D'], inrow=cur['inrow'], outrow=cur['outrow'],
                   direct=sorted(recompute_direct(ls_copy(cur))['direct']))
        log('LSPLACE', json.dumps(fpo))
    res = dict(id=A.id, W=W, H=H, inrows=INR, outrows=OUTR, found=found, time=round(time.time() - t0, 1), log=LOG)
    if A.out: json.dump(res, open(A.out, 'w'), indent=1)
    log('RESULT', 'FOUND' if found else 'NOFIND', '%.0fs' % (time.time() - t0))
    sys.exit(0)
for k in range(A.placements):
    if A.fixplace:
        fp = json.load(open(A.fixplace))
        pl = dict(P={int(j): (tuple(c), o) for j, (c, o) in fp['P'].items()}, D={int(e): d for e, d in fp['D'].items()},
                  inrow={int(i): r for i, r in fp['inrow'].items()}, outrow={int(b): r for b, r in fp['outrow'].items()},
                  direct=set(fp.get('direct', [])), cost=0, status='FIXED'); why = None
    else:
        pl, why = place(A.seed * 100 + k, forbid=tried, penal=penal if A.feedback else None, nogoods=nogoods if A.feedback else ())
    if pl is None:
        log('placement', k, 'none:', why); break
    tried.append([(j, c, o) for j, (c, o) in pl['P'].items()])
    log('placement', k, pl['status'], 'cost', pl['cost'], 'direct', len(pl['direct']), '%.0fs' % (time.time() - t0))
    grid, why = route(pl, A.rounds)
    if grid is None and A.feedback and LASTFAIL:
        for t in LASTFAIL['tiles']:
            for dx in (-1, 0, 1):
                for dy in (-1, 0, 1):
                    q = (t[0] + dx, t[1] + dy)
                    if inside(q): penal[q] = penal.get(q, 0) + (6 if dx == dy == 0 else 2)
        js = LASTFAIL['splitters']
        ng = dict(z=[(j, pl['P'][j][0], pl['P'][j][1]) for j in js],
                  w=[(e, d) for e, d in pl['D'].items() if ARCS[e][0][0] == 'S' and ARCS[e][0][1] in js])
        nogoods.append(ng)
        log('  feedback: %d penalised tiles, nogood over %d splitters' % (len(penal), len(js)))
    log('  route:', why, '%.0fs' % (time.time() - t0))
    if grid is None: continue
    ok, reason = exact_check(win, grid)
    log('  exact_check:', ok, reason)
    rows = [''.join(grid.get((x, y), '..') for x in range(W)) for y in range(H)]
    for r in rows: log('   ', r)
    if ok:
        found = rows; break
res = dict(id=A.id, W=W, H=H, inrows=INR, outrows=OUTR, found=found, time=round(time.time() - t0, 1), log=LOG)
if A.out: json.dump(res, open(A.out, 'w'), indent=1)
log('RESULT', 'FOUND' if found else 'NOFIND', '%.0fs' % (time.time() - t0))
