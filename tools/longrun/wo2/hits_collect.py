"""18.AC: collect every hit grid printed by a wo2 run, exact_check each, and list the distinct NETWORKS.
Usage: python3 -I hits_collect.py N H W RAW_LOG [RAW_LOG ...] [--in 0,1,2 --out 0,1,2] [--json OUT.json]
RAW_LOG = the unfiltered stdout of wo2 (GRID ... END blocks); ab_run.py does not echo grids, so W=18 jobs tee the raw output.
Network of a layout: the directed multigraph whose nodes are the input ports (by row), the output ports (by row), every
splitter and every merge tile (a tile fed from 2 or more sides), with an edge for each item path between them that runs
only through plain belts / tunnels. Two layouts are the same network when these labelled multigraphs are isomorphic
(port nodes keep their row labels; node kinds: in, out, split2, split3, merge; a splitter with one accepting side is a belt) up to the top/bottom mirror.
Grouping: an invariant key (upward and downward cone hashes) buckets the networks, then an exact backtracking
isomorphism test splits any bucket that holds non-isomorphic graphs, so the count is exact.
Prints: grids, exact_ok, mismatches, distinct networks, and per network: count of layouts, node/edge summary, one layout."""
import sys, os, json, hashlib, itertools
from collections import defaultdict, Counter
R = os.environ.get('BMROOT') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check

DIRS = {'N': (0, -1), 'W': (-1, 0), 'S': (0, 1), 'E': (1, 0)}
ORI = {'0': 'N', '1': 'W', '2': 'S'}
LEFT = {'N': 'W', 'W': 'S', 'S': 'E', 'E': 'N'}
RIGHT = {v: k for k, v in LEFT.items()}
OPP = {'N': 'S', 'S': 'N', 'W': 'E', 'E': 'W'}

def pushes(c):
    k, o = c[0], ORI[c[1]]
    if k in 'BO': return [o]
    if k == 'S': return [o, LEFT[o], RIGHT[o]]
    return []

def accepts(c, d):
    """does piece c accept an item moving in direction d (d = the push direction of the sender)?"""
    k, o = c[0], ORI[c[1]]
    if k == 'B': return o != OPP[d]
    if k in 'SI': return o == d
    return False

def graph(g, H, W, ins, outs):
    succ = defaultdict(list)                     # tile -> list of tiles / ('out', r)
    for (x, y), c in g.items():
        if c[0] == 'I':                           # west-facing entrance pairs with the FIRST exit to its west
            for x2 in range(x - 1, -1, -1):
                if g.get((x2, y), '')[:1] == 'O': succ[(x, y)].append((x2, y)); break
            continue
        for d in pushes(c):
            dx, dy = DIRS[d]; q = (x + dx, y + dy)
            if q[0] < 0 and d == 'W':
                if y in outs: succ[(x, y)].append(('out', y))
            elif q in g and accepts(g[q], d):
                succ[(x, y)].append(q)
    for r in ins:
        if (W - 1, r) in g: succ[('in', r)].append((W - 1, r))
    pred = Counter(q for p in succ for q in succ[p])
    def kind(p):
        if p[0] in ('in', 'out'): return '%s%d' % p
        c = g[p]
        if c[0] == 'S' and len(succ[p]) >= 2: return 'split%d' % len(succ[p])   # a splitter with one accepting side acts as a belt
        if pred[p] >= 2: return 'merge%d' % pred[p]
        return None
    nodes = [p for p in list(succ) + [q for p in succ for q in succ[p]] if kind(p)]
    nodes = sorted(set(nodes), key=str)
    edges = Counter()
    for u in nodes:
        for q in succ[u]:
            seen = 0
            while not kind(q):
                nx = succ[q]
                if len(nx) != 1: raise ValueError('belt with %d outputs at %s' % (len(nx), q))
                q = nx[0]; seen += 1
                if seen > 10 * W * H: raise ValueError('cycle')
            edges[(u, q)] += 1
    lab = {u: kind(u) for u in nodes}
    return lab, edges

def mirror(lab, edges, H):
    def m(p):
        if p[0] in ('in', 'out'): return (p[0], H - 1 - p[1])
        return ('t', p[0], H - 1 - p[1])
    def ml(s):
        for pre in ('in', 'out'):
            if s.startswith(pre) and s[len(pre):].isdigit(): return pre + str(H - 1 - int(s[len(pre):]))
        return s
    return {m(u): ml(l) for u, l in lab.items()}, Counter({(m(u), m(v)): k for (u, v), k in edges.items()})

def inv_key(lab, edges):
    ins, outs = defaultdict(list), defaultdict(list)
    for (u, v), k in edges.items():
        outs[u].append((v, k)); ins[v].append((u, k))
    up, dn = {}, {}
    def h(s): return hashlib.sha1(s.encode()).hexdigest()[:16]
    def U(u):
        if u not in up: up[u] = h(lab[u] + '<' + ','.join(sorted('%s*%d' % (U(p), k) for p, k in ins[u])))
        return up[u]
    def D(u):
        if u not in dn: dn[u] = h(lab[u] + '>' + ','.join(sorted('%s*%d' % (D(q), k) for q, k in outs[u])))
        return dn[u]
    sys.setrecursionlimit(10000)
    nid = {u: U(u) + D(u) for u in lab}
    return h('|'.join(sorted(nid.values())) + '#' + '|'.join(sorted('%s>%s*%d' % (nid[u], nid[v], k) for (u, v), k in edges.items()))), nid

def isomorphic(A, B):
    (la, ea, na), (lb, eb, nb) = A, B
    if sorted(na.values()) != sorted(nb.values()) or len(ea) != len(eb): return False
    cls = defaultdict(list)
    for v, c in nb.items(): cls[c].append(v)
    order = sorted(la, key=lambda u: len(cls[na[u]]))
    mp, used = {}, set()
    def ok(u):
        for (x, y), k in ea.items():
            if x in mp and y in mp and (x == u or y == u) and eb.get((mp[x], mp[y]), 0) != k: return False
        return True
    def bt(i):
        if i == len(order): return all(eb.get((mp[x], mp[y]), 0) == k for (x, y), k in ea.items())
        u = order[i]
        for v in cls[na[u]]:
            if v in used: continue
            mp[u] = v; used.add(v)
            if ok(u) and bt(i + 1): return True
            del mp[u]; used.discard(v)
        return False
    return bt(0)

def main():
    a = sys.argv[1:]
    def opt(k, d=None):
        if k in a: i = a.index(k); v = a[i + 1]; del a[i:i + 2]; return v
        return d
    N, H, W = int(a[0]), int(a[1]), int(a[2])
    ins = [int(v) for v in opt('--in', ','.join(map(str, range(N)))).split(',')]
    outs = [int(v) for v in opt('--out', ','.join(map(str, range(N)))).split(',')]
    js = opt('--json')
    files = a[3:]
    win = balancer_window(N, N, W, H, ins, outs)
    nets = defaultdict(list)       # key -> list of [rep (lab, edges, nid), count, grid text]
    grids = okc = bad = 0; seen_grids = set()
    for fn in files:
        L = open(fn).read().splitlines(); i = 0
        while i < len(L):
            if not L[i].startswith('GRID'): i += 1; continue
            rows = L[i + 1:i + 1 + H]; i += H + 2
            txt = '\n'.join(rows)
            grids += 1
            if txt in seen_grids: continue
            seen_grids.add(txt)
            g = {(x, y): c for y, row in enumerate(rows) for x, c in enumerate(row.split()) if c != '..'}
            r = exact_check(win, g)
            if not r[0]: bad += 1; print('MISMATCH', r, '\n' + txt); continue
            okc += 1
            lab, ed = graph(g, H, W, ins, outs)
            k1, n1 = inv_key(lab, ed); ml, me = mirror(lab, ed, H); k2, n2 = inv_key(ml, me)
            rep = (lab, ed, n1) if k1 <= k2 else (ml, me, n2); key = min(k1, k2)
            for ent in nets[key]:
                if isomorphic(rep, ent[0]) or isomorphic(rep, ent[3]): ent[1] += 1; break
            else:
                other = (ml, me, n2) if k1 <= k2 else (lab, ed, n1)
                nets[key].append([rep, 1, txt, other])
    allnets = [e for k in sorted(nets) for e in nets[k]]
    print('grids %d distinct grids %d exact_ok %d mismatches %d networks %d' % (grids, len(seen_grids), okc, bad, len(allnets)))
    out = []
    for n, e in enumerate(sorted(allnets, key=lambda e: -e[1])):
        lab, ed = e[0][0], e[0][1]
        kinds = Counter(l for l in lab.values() if not l.startswith(('in', 'out')))
        print('NETWORK %d layouts %d nodes %s edges %d' % (n, e[1], dict(sorted(kinds.items())), sum(ed.values())))
        print(e[2])
        out.append({'layouts': e[1], 'kinds': dict(kinds), 'edges': sum(ed.values()), 'example': e[2]})
    if js: json.dump({'N': N, 'H': H, 'W': W, 'grids': grids, 'exact_ok': okc, 'mismatches': bad, 'networks': out}, open(js, 'w'), indent=1)

if __name__ == '__main__':
    main()
