"""18.AH network data: the position-free network of every solve in a list, canonical up to relabelling, with features,
and a comparison with the census (proofs/census/networks_small/r_N_N_s*.txt).
Network = census contraction: arcs from each input and each linked slot of each REAL splitter (>= 2 linked outputs)
to its sink (a real splitter's back or an output), following belts, tunnels, storages and corner splitters (each has one
way out); merge trees fold into their sink. Inputs are unlabelled, splitters and outputs are relabelled (canonical form
= smallest code over relabellings, searched within Weisfeiler-Lehman colour classes; exact).
Features: s (splitters), three (3-way count), merges (sum over sinks of indegree - 1), cyc (splitters on a cycle), finest
(lcm of the per-item flow denominators on arcs), cutw (cut width: min over splitter orders of the max number of arcs
from {inputs, first splitters} to the rest), depth (longest input-to-output path in the condensation).
Usage: python3 -I netdata.py N FILE[+FILE..] [--census SMAX] [--json OUT]    (FILE: allsol .jsonl or Map .json; the box is
read from each grid; a tag per file = its name)"""
import sys, os, json, itertools, math, collections
from fractions import Fraction
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from necform import links_of, sinks_of, balancer_window
from bmsolver.design import Design
from bmsolver.pieces import push_dirs, step


def layout_net(rec, N):
    grid = rec['grid']; H = len(grid); W = len(grid[0]) // 2
    ins = [p[1] for p in rec['ins']]; outs = [p[1] for p in rec['outs']]
    win = balancer_window(N, N, W, H, ins, outs)
    g = {(x // 2, y): r[x:x + 2] for y, r in enumerate(grid) for x in range(0, len(r), 2) if r[x] != '.'}
    d = Design(g); L, lk = links_of(g, win); S = sinks_of(win)
    real = sorted(p for p, c in g.items() if c[0] == 'S' and len(lk[p]) >= 2); sid = {p: j for j, p in enumerate(real)}
    orow = sorted(outs)
    nxt = {p: [] for p in g}
    for p, q, k in d.links(): nxt[p].append(q)
    for (p, od) in S:
        if p in g and od in push_dirs(g[p]): nxt[p].append(('O', orow.index(p[1])))
    def follow(q):
        seen = set()
        while True:
            if q[0] == 'O': return q
            if q in sid: return ('S', sid[q])
            if q in seen or len(nxt[q]) != 1: raise ValueError('not a pass-through chain at %s' % (q,))
            seen.add(q); q = nxt[q][0]
    arcs = []
    for (p, od), (k, v) in win.ports.items():
        if k == 'in': arcs.append((('I',), follow(p)))
    for p in real:
        for dd in lk[p]:
            t = ('O', orow.index(p[1])) if (p, dd) in S else follow(step(p, dd))
            arcs.append((('S', sid[p]), t))
    return len(real), len(orow), arcs


def reduce_net(s, arcs):
    """census reduction (same flows): drop a slot into its own splitter; a splitter left with one way out, or whose slots
    all go to one sink, is a belt (its in-arcs go to that sink). Returns (s', arcs', removed slots, removed splitters)."""
    arcs = list(arcs); ds = dsp = 0
    while True:
        ch = False
        for j in range(s):
            self_ = [i for i, (a, b) in enumerate(arcs) if a == ('S', j) and b == ('S', j)]
            if self_:
                arcs = [x for i, x in enumerate(arcs) if i not in self_]; ds += len(self_); ch = True; break
            outs = set(b for a, b in arcs if a == ('S', j))
            if len(outs) == 1:
                t = outs.pop(); dsp += 1; ch = True
                arcs = [(a, t if b == ('S', j) else b) for a, b in arcs if a != ('S', j)]
                ren = lambda v: ('S', v[1] - 1) if v[0] == 'S' and v[1] > j else v
                arcs = [(ren(a), ren(b)) for a, b in arcs]; s -= 1; break
        if not ch: return s, arcs, ds, dsp


def canon(s, m, arcs):
    """exact canonical code: min over splitter / output relabellings, splitters restricted to WL colour order"""
    col = {j: 0 for j in range(s)}
    for _ in range(s + 1):
        sig = {}
        for j in range(s):
            o = sorted(('S', col[b[1]]) if b[0] == 'S' else ('O',) for a, b in arcs if a == ('S', j))
            i = sorted(('S', col[a[1]]) if a[0] == 'S' else ('I',) for a, b in arcs if b == ('S', j))
            sig[j] = (col[j], tuple(o), tuple(i))
        keys = sorted(set(sig.values())); new = {j: keys.index(sig[j]) for j in range(s)}
        if len(set(new.values())) == len(set(col.values())): col = new; break
        col = new
    classes = collections.defaultdict(list)
    for j in range(s): classes[col[j]].append(j)
    order = sorted(classes)
    best = None
    for parts in itertools.product(*[itertools.permutations(classes[c]) for c in order]):
        seq = [j for part in parts for j in part]; ps = {j: i for i, j in enumerate(seq)}
        for po in itertools.permutations(range(m)):
            mp = lambda v: ('S', ps[v[1]]) if v[0] == 'S' else ('O', po[v[1]]) if v[0] == 'O' else ('I',)
            code = tuple(sorted((mp(a), mp(b)) for a, b in arcs))
            if best is None or code < best: best = code
    return best


def features(s, m, arcs, N):
    k = collections.Counter(a[1] for a, b in arcs if a[0] == 'S')
    indeg = collections.Counter(b for a, b in arcs)
    # per-item flows: inputs are anonymous in the code, so items are taken per input arc (input i = item i)
    inp = [b for a, b in arcs if a == ('I',)]
    fin = 1; maxload = Fraction(0)
    for it in range(len(inp)):
        # x_j = inflow of splitter j for item it; x = e + A x
        A = [[Fraction(0)] * s for _ in range(s)]; e = [Fraction(0)] * s
        if inp[it][0] == 'S': e[inp[it][1]] += 1
        for a, b in arcs:
            if a[0] == 'S' and b[0] == 'S': A[b[1]][a[1]] += Fraction(1, k[a[1]])
        M = [[(Fraction(1) if i == j else Fraction(0)) - A[i][j] for j in range(s)] + [e[i]] for i in range(s)]
        for c in range(s):
            pv = next(r for r in range(c, s) if M[r][c] != 0); M[c], M[pv] = M[pv], M[c]
            f = M[c][c]; M[c] = [v / f for v in M[c]]
            for r in range(s):
                if r != c and M[r][c] != 0: g = M[r][c]; M[r] = [a - g * b for a, b in zip(M[r], M[c])]
        x = [M[i][s] for i in range(s)]
        for j in range(s):
            v = x[j] / k[j]
            if v: fin = fin * v.denominator // math.gcd(fin, v.denominator)
    # cycles: splitters in a nontrivial strongly connected component (or with a self-loop)
    adj = collections.defaultdict(set)
    for a, b in arcs:
        if a[0] == 'S' and b[0] == 'S': adj[a[1]].add(b[1])
    reach = {j: set() for j in range(s)}
    for j in range(s):
        st = list(adj[j])
        while st:
            v = st.pop()
            if v in reach[j]: continue
            reach[j].add(v); st += adj[v]
    cyc = sum(1 for j in range(s) if j in reach[j])
    # cut width by DP over subsets
    def cut(P):
        left = lambda v: v == ('I',) or (v[0] == 'S' and v[1] in P)
        right = lambda v: v[0] == 'O' or (v[0] == 'S' and v[1] not in P)
        return sum(1 for a, b in arcs if left(a) and right(b))
    best = {0: 0}
    for mask in range(1, 1 << s):
        P = {j for j in range(s) if mask >> j & 1}; c = cut(P)
        best[mask] = min(max(best[mask ^ (1 << j)], c) for j in P)
    cutw = max(best[(1 << s) - 1], cut(set()))
    return {'s': s, 'three': sum(1 for j in k if k[j] == 3), 'merges': sum(v - 1 for v in indeg.values() if v > 1),
            'cyc': cyc, 'finest': fin, 'cutw': cutw}


def census(N, smax):
    out = []
    for s in range(0, smax + 1):
        f = os.path.join(os.environ.get('CENSUS', 'census'), 'r_%d_%d_s%d.txt' % (N, N, s))
        if not os.path.exists(f): continue
        for line in open(f):
            if not line.startswith('k:'): continue
            a, b = line.split('|'); k = [int(x) for x in a.split(':')[1].split()]; t = [int(x) for x in b.split(':')[1].split()]
            src = [('I',)] * N
            for j in range(len(k)): src += [('S', j)] * k[j]
            arcs = [(sr, ('S', x) if x < len(k) else ('O', x - len(k))) for sr, x in zip(src, t)]
            out.append((len(k), arcs))
    return out


if __name__ == '__main__':
    a = sys.argv[1:]; N = int(a[0]); files = a[1].split('+')
    smax = int(a[a.index('--census') + 1]) if '--census' in a else -1
    jout = a[a.index('--json') + 1] if '--json' in a else None
    RAW = '--raw' in a
    nets = {}
    for f in files:
        txt = open(f).read()
        recs = json.loads(txt)['solves'] if f.endswith('.json') else [json.loads(l) for l in txt.splitlines() if l.strip()]
        tag = os.path.basename(f).rsplit('.', 1)[0]
        for r in recs:
            tg = r.get('tag', tag)
            try:
                s0, m, arcs0 = layout_net(r, N)
            except Exception as ex:
                print('  SKIP %s %s: %s' % (tg, r.get('id', ''), ex)); continue
            s, arcs, ds, dsp = reduce_net(s0, arcs0)
            raw = canon(s0, m, arcs0) if RAW else None; c = canon(s, m, arcs)
            if c not in nets: nets[c] = {'feat': features(s, m, arcs, N), 'boxes': collections.Counter(), 's': s, 'raw': set(), 'deg': collections.Counter()}
            nets[c]['boxes'][tg] += 1; nets[c]['raw'].add(raw); nets[c]['deg'][(ds, dsp)] += 1
    cen = {}
    if smax >= 0:
        ncl = 0
        for s, arcs in census(N, smax):
            c = canon(s, N, arcs); ncl += 1
            assert reduce_net(s, arcs)[1] == arcs, 'census net not reduced'
            cen[c] = features(s, N, arcs, N)
        print('CENSUS lines %d, distinct canonical %d' % (ncl, len(cen)))
    print('NETDATA N %d: layouts %d, distinct networks %d' % (N, sum(sum(v['boxes'].values()) for v in nets.values()), len(nets)))
    for c, v in sorted(nets.items(), key=lambda kv: (kv[1]['s'], -sum(kv[1]['boxes'].values()))):
        print('  net s=%d %s in census(s<=%d): %s | boxes %s' % (v['s'], v['feat'], smax, 'yes' if c in cen else ('n/a' if v['s'] > smax else 'NO'), dict(v['boxes'])))
        print('      layouts %d; degenerate (selfslots, belt-splitters) %s; raw networks %d' % (sum(v['boxes'].values()), dict(v['deg']), len(v['raw'])))
    if cen:
        used = set(nets) & set(cen)
        print('CENSUS s<=%d: %d networks, %d appear in these lists' % (smax, len(cen), len(used)))
        for key in ('s', 'three', 'merges', 'cyc', 'finest', 'cutw'):
            ca = collections.Counter(v[key] for v in cen.values()); cu = collections.Counter(cen[c][key] for c in used)
            print('   %-7s census %s | placed %s' % (key, dict(sorted(ca.items())), dict(sorted(cu.items()))))
    if jout:
        json.dump({'nets': [{'code': repr(c), 'feat': v['feat'], 'boxes': dict(v['boxes']), 'deg': {repr(k): x for k, x in v['deg'].items()}, 'census': c in cen} for c, v in nets.items()],
                   'census': [{'code': repr(c), 'feat': f, 'placed': c in nets} for c, f in cen.items()]}, open(jout, 'w'), indent=0)
