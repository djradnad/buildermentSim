"""18.AL connect-the-ends v2 on the CP-SAT fold (bmsolver.netplace.build_fold, unchanged; read-only import) with
optional additions, each sound for FIND (a found grid is re-checked exactly):
  --a  splitters first: fixed search over the splitter placement literals (A[p, j]) and splitter tiles, then default
  --b  cut capacity: every vertical cut between columns must be crossed westward by >= N active links (surface or
       tunnel): N units cross it net westward and a link carries <= 1 (exact_check 'overfull'); plus tiles >= S
  --c  normal form (18.AH N3, storage-free): a one-output ('plain') splitter whose only output is direction e is
       forbidden unless some neighbouring splitter tile pushes into it from a side the belt B_e would accept (else
       B_e replaces it with no new link: same network, so a representative survives)
  --free  port rows free (contiguous groups anywhere on E/W) instead of the record's rows a, b
  python3 -I netfold2.py FILE.json IDX N W H a b TIMEOUT SEED [--a] [--b] [--c] [--free]"""
import sys, os, json, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
R = os.environ.get('BMROOT', '/home/claude/buildermentsim')
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check
from bmsolver import spec as SP
from bmsolver.netplace import build_fold, check_layout
from ortools.sat.python import cp_model
from netdata import layout_net, reduce_net
from netfold import to_kt
DV = [(0, -1), (-1, 0), (0, 1), (1, 0)]
def stp(p, d): return (p[0] + DV[d][0], p[1] + DV[d][1])
def spush(o): return [o, (o + 1) % 4, (o + 3) % 4]

def main():
    a = sys.argv[1:]; flags = {x for x in a if x.startswith('--')}; a = [x for x in a if not x.startswith('--')]
    fn, idx = a[0], int(a[1]); N, W, H, ra, rb = map(int, a[2:7]); tmo = float(a[7]); seed = int(a[8])
    rec = json.load(open(fn))['solves'][idx]
    s0, m, arcs0 = layout_net(rec, N); s, arcs, _, _ = reduce_net(s0, arcs0); k, tgt = to_kt(s, N, arcs)
    if '--free' in flags:
        win = SP.Spec([SP.Group('E', N)], [SP.Group('W', N)], mix=True).window(W, H)
    else:
        win = balancer_window(N, N, W, H, list(range(ra, ra + N)), list(range(rb, rb + N)))
    t0 = time.time()
    mod = build_fold(k, tgt, N, N, win); mm, X = mod.m, mod.X; S = len(k)
    cells = set(mod.cells)
    if '--b' in flags:
        for c in range(W - 1):
            west = [l for (p, q, l, kind) in mod.links if p is not None and q is not None and kind in ('push', 'ug')
                    and p[0] > c >= q[0] and p[1] == q[1]]
            mm.Add(sum(west) >= N)
        mm.Add(sum(v for (p, kc), v in X.items() if kc not in ('E', 'M')) >= S)
    if '--c' in flags:
        plink = {(p, (q[0] - p[0], q[1] - p[1])): l for (p, q, l, kind) in mod.links if kind == 'push' and p is not None and q is not None}
        nadd = 0
        for p in cells:
            for o in range(4):
                sv = X.get((p, 'S%d' % o))
                if sv is None: continue
                dl = {e: plink.get((p, DV[e])) for e in spush(o)}
                if any(v is None for v in dl.values()): continue        # pushes off the box (ports): left alone
                for e in spush(o):
                    # who could push into p from a side B_e accepts (item moving mv, mv != opposite(e))
                    helpers = []
                    for dq in range(4):
                        q = stp(p, dq); mv = (dq + 2) % 4
                        if q not in cells or mv == (e + 2) % 4: continue
                        for o2 in range(4):
                            if mv in spush(o2) and (q, 'S%d' % o2) in X: helpers.append(X[q, 'S%d' % o2])
                    lits = [sv.Not(), dl[e].Not()] + [dl[f] for f in spush(o) if f != e] + helpers
                    mm.AddBoolOr(lits); nadd += 1
    if '--pin' in flags:                 # soundness test: the record's own grid must stay feasible
        for y, r in enumerate(rec['grid']):
            for x in range(W):
                c = r[2 * x:2 * x + 2]
                if c != '..' and (( x, y), c) in X: mm.Add(X[(x, y), c] == 1)
                elif c == '..' and ((x, y), 'E') in X: mm.Add(X[(x, y), 'E'] == 1)
    if '--a' in flags:
        dec = [mod.A[p, j] for j in range(S) for p in sorted(cells)]
        mm.AddDecisionStrategy(dec, cp_model.CHOOSE_FIRST, cp_model.SELECT_MAX_VALUE)
    sv = cp_model.CpSolver(); P = sv.parameters
    P.max_time_in_seconds = tmo; P.num_workers = 1; P.random_seed = seed
    if '--a' in flags: P.search_branching = cp_model.FIXED_SEARCH
    st = sv.Solve(mm); el = time.time() - t0
    name = {cp_model.OPTIMAL: 'FOUND', cp_model.FEASIBLE: 'FOUND', cp_model.INFEASIBLE: 'INFEASIBLE'}.get(st, 'UNKNOWN')
    line = 'FOLD2 %s#%d box %d:%dx%d:%s flags %s seed %d %s time %.1f' % (rec.get('id'), idx, N, W, H, 'free' if '--free' in flags else '%d:%d' % (ra, rb), ''.join(sorted(f[2:] for f in flags)) or '-', seed, name, el)
    if name == 'FOUND':
        g = {p: v for p, v in mod.grid(sv).items() if v}
        ins = sorted(p[1] for p in g if p[0] == W - 1); 
        line += ' check_layout %s' % check_layout(g, win, N)
        # exact_check needs pinned rows: try every contiguous pair of port rows
        ex = any(exact_check(balancer_window(N, N, W, H, list(range(i, i + N)), list(range(o, o + N))), g)[0] for i in range(H - N + 1) for o in range(H - N + 1))
        line += ' exact_check %s' % ex
        if not ex: line = line.replace(' FOUND ', ' FOUND-UNCHECKED ')
        print(line); print('\n'.join(''.join(g.get((x, y), '..') for x in range(W)) for y in range(H)))
    else: print(line)
main()
