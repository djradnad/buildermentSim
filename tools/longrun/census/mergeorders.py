"""Census networks to netplace networks, one per merge order (RESEARCH 18.G2 (iii)).
  mergeorders.py LIST N M [--offthirds] > NETS.jsonl
LIST holds netenum lines "k: k_0 .. k_{S-1} | t: targets" (arcs in queue order: the N inputs, then each splitter's
k_j slots; target j < S is splitter j's back, S + b is output b). The census folds every merge tree into its sink;
netplace places explicit merge nodes (a belt or underground exit taking 2 or 3 inputs), so a sink fed by several arcs
is expanded into every merge tree whose nodes take 2 or 3 inputs. Two merge orders that a relabelling of inputs,
splitters and outputs keeping the census network maps onto each other are one placement problem (netplace ports are
interchangeable), so one of each such class is written. Every network's flows are checked exactly (each output 1/M
of each input, no edge above one belt at input rate min(1, M/N)).
--offthirds keeps only networks with some arc flow off the 1/3 lattice (signed s18 item 7: needed at 3:3 17x3).
One JSON line per merge order: {"id": "s<S>_<network>_<order>", "census": line, "orders": count, "net": netplace net}."""
import itertools
import json
import math
import os
import sys
from collections import Counter
from fractions import Fraction as F

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
from bmsolver.netplace import flows_exact  # noqa: E402


def parse(line):
    a, b = line.split('|')
    return [int(x) for x in a.split(':')[1].split()], [int(x) for x in b.split(':')[1].split()]


def trees(leaves):
    """every merge tree over the multiset leaves (nodes of 2 or 3 children), as canonical nested tuples"""
    if len(leaves) == 1:
        return {leaves[0]}
    out = set()
    first, rest = leaves[0], leaves[1:]
    for nb in (2, 3):                                   # blocks: the first leaf in block 0, the rest assigned freely
        for assign in itertools.product(range(nb), repeat=len(rest)):
            if any(i not in assign for i in range(1, nb)):
                continue                                # every block used (repeats fold in the set)
            blocks = [[first]] + [[] for _ in range(nb - 1)]
            for x, i in zip(rest, assign):
                blocks[i].append(x)
            for kids in itertools.product(*(sorted(trees(sorted(b)), key=repr) for b in blocks)):
                out.add(('M',) + tuple(sorted(kids, key=repr)))
    return out


def relabel(t, f):
    if t[0] != 'M':
        return f(t)
    return ('M',) + tuple(sorted((relabel(c, f) for c in t[1:]), key=repr))


def orders(n, m, k, tgt):
    """the merge orders of one census network, one per symmetry class: [{sink: tree}]"""
    S = len(k)
    srcl = [('I', i) for i in range(n)] + [('S', j) for j in range(S) for _ in range(k[j])]
    sink = lambda x: ('S', x) if x < S else ('O', x - S)
    arcs = Counter((s, sink(x)) for s, x in zip(srcl, tgt))
    groups = {}
    for s, x in zip(srcl, tgt):
        groups.setdefault(sink(x), []).append(s)
    multi = sorted(t for t, g in groups.items() if len(g) > 1)
    auts = []
    for pi in itertools.permutations(range(n)):
        for ps in itertools.permutations(range(S)):
            if any(k[ps[j]] != k[j] for j in range(S)):
                continue
            for po in itertools.permutations(range(m)):
                f = lambda v, pi=pi, ps=ps, po=po: (v[0], (pi if v[0] == 'I' else ps if v[0] == 'S' else po)[v[1]])
                if Counter((f(a), f(b)) for (a, b), c in arcs.items() for _ in range(c)) == arcs:
                    auts.append(f)
    seen, res = set(), []
    for choice in itertools.product(*(sorted(trees(sorted(groups[t])), key=repr) for t in multi)):
        key = min(tuple(sorted((f(t), relabel(tr, f)) for t, tr in zip(multi, choice))) for f in auts)
        if key not in seen:
            seen.add(key)
            res.append(dict(zip(multi, choice)))
    return res


def to_net(n, m, k, tgt, order):
    """netplace network: census arcs are edges 0.. in queue order; each merge node adds its out-edge"""
    S = len(k)
    srcl = [('I', i) for i in range(n)] + [('S', j) for j in range(S) for _ in range(k[j])]
    sink = lambda x: ('S', x) if x < S else ('O', x - S)
    free = {}                                           # (source label, sink) -> its arc edges not yet placed
    for e, (s, x) in enumerate(zip(srcl, tgt)):
        free.setdefault((s, sink(x)), []).append(e)
    E, merge = [len(srcl)], []

    def build(t, tr):
        if tr[0] != 'M':
            return free[tr, t].pop()
        ins = [build(t, c) for c in tr[1:]]
        e = E[0]
        E[0] += 1
        merge.append((ins, e))
        return e
    into = {}
    for x in sorted(set(tgt)):
        t = sink(x)
        into[t] = build(t, order[t]) if t in order else next(es for key, es in free.items() if key[1] == t and es).pop()
    pos, split = n, []
    for j in range(S):
        split.append((into[('S', j)], list(range(pos, pos + k[j]))))
        pos += k[j]
    return dict(edges=E[0], src=list(range(n)), snk=[into[('O', b)] for b in range(m)], split=split, merge=merge)


def check(n, m, net):
    fl = flows_exact(net)
    r = min(F(1), F(m, n))
    return all(v == F(1, m) for e in net['snk'] for v in fl[e]) and all(r * sum(fl[e]) <= 1 for e in range(net['edges']))


def off_thirds(n, net, narcs):
    fl = flows_exact(net)
    L = 1
    for e in range(narcs):
        for v in fl[e]:
            L = L * v.denominator // math.gcd(L, v.denominator)
    return 3 % L != 0


def main():
    path, n, m = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    offthirds = '--offthirds' in sys.argv
    s = None
    nets = kept = total = 0
    for idx, line in enumerate(l for l in open(path) if '|' in l and not l.startswith('#')):
        k, tgt = parse(line)
        s = len(k)
        nets += 1
        os_ = orders(n, m, k, tgt)
        if offthirds and not off_thirds(n, to_net(n, m, k, tgt, os_[0]), n + sum(k)):
            continue
        kept += 1
        for o, order in enumerate(os_):
            net = to_net(n, m, k, tgt, order)
            assert check(n, m, net), (line, o)
            assert all(2 <= len(a) <= 3 for a, b in net['merge'])
            print(json.dumps(dict(id='s%d_%d_%d' % (s, idx, o), census=line.strip(), orders=len(os_), net=net)))
            total += 1
    print('# %s: %d networks, %d kept%s, %d merge orders' % (os.path.basename(path), nets, kept,
          ' (off the 1/3 lattice)' if offthirds else '', total), file=sys.stderr)


if __name__ == '__main__':
    main()
