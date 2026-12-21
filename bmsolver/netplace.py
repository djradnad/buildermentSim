"""Network first, then placement: lay out a FIXED splitter network with a pure true/false model.

The flow model (model.py) decides pieces and integer flows together. Here the network is given: which splitters
there are, which belt merges, and which edge runs from where to where. Every link then just carries one edge
label, so the model has no numbers at all, which SAT solvers handle best.

    net = extract(grid, win)          # the network of a solved layout
    r = place(net, win2)              # does that network fit in another window?

A network is a dict:
    edges      number of edges (labelled 0..edges-1)
    src        edges that enter from input ports (one per input)
    snk        edges that leave through output ports (one per output)
    split      [(in_edge, [out_edges])]      one per splitter
    merge      [([in_edges], out_edge)]      one per belt tile that takes from more than one side, or
                                             underground exit fed by more than one entrance
Ports are interchangeable: any input port may carry any src edge, any output port any snk edge.

Rules on top of model.py's pieces and links (exact game links):
    a splitter tile is one splitter node: its input carries the node's in-edge, its outputs exactly its out-edges
    a belt tile is a merge node (several inputs) or passes its single input's edge on
    underground entrances and exits pass their edge on (one entrance per exit)
A label path cannot loop back into itself (a belt that is not a merge has one input), so every edge runs from its
start node to its end node. A node's outputs (a merge's inputs) must carry different edges: without that, edges can
be duplicated in a closed cascade and the layout realises a different network. Not used for proofs on its own: a proof needs every possible network (see search).
"""
import time
from ortools.sat.python import cp_model

from .model import Model
from .pieces import DIRS


def _port_terms(mod, win):
    """[(tile, kind 'in'|'out', literal or True)] for every possible port use."""
    terms = []
    cellset = set(mod.cells)
    for p in mod.cells:
        for d in range(4):
            q = (p[0] + DIRS[d][0], p[1] + DIRS[d][1])
            if q in cellset:
                continue
            spec = win.ports.get((p, d))
            if spec is not None:
                kind = spec[0] if isinstance(spec, tuple) else spec
                if kind in ('in', 'out'):
                    terms.append((p, kind, True))
                continue
            for lit, kind, vec in mod.optional.get((p, d), []):
                terms.append((p, kind, lit))
    return terms


def extract(grid, win):
    """The network of a finished layout (grid: tile -> code) in its window."""
    w = _copy_window(win)
    w.fixed = {p: grid.get(p) for p in [(x, y) for x in range(win.W) for y in range(win.H)] if p not in win.blocked}
    # with flows the model settles which port rows are used; a layout that doesn't work as the spec asks (only
    # while testing) falls back to pieces and links alone, where the port rows may be read ambiguously
    for flows in (True, False):
        mod = Model(w, flows=flows)
        sv = cp_model.CpSolver()
        sv.parameters.max_time_in_seconds = 60
        st = sv.Solve(mod.m)
        if st in (cp_model.OPTIMAL, cp_model.FEASIBLE):
            break
    assert st in (cp_model.OPTIMAL, cp_model.FEASIBLE), 'layout does not fit its window'
    val = lambda l: True if l is True else bool(sv.Value(l))
    links = [(p, q) for (p, q, l, kind) in mod.links if val(l)]
    terms = [(p, k) for (p, k, l) in _port_terms(mod, w) if val(l)]
    ins = {p: [] for p in mod.cells}       # tile -> in-terms: ('L', link index) or ('P', term index)
    outs = {p: [] for p in mod.cells}
    for i, (p, q) in enumerate(links):
        outs[p].append(('L', i))
        ins[q].append(('L', i))
    for j, (p, k) in enumerate(terms):
        (ins if k == 'in' else outs)[p].append(('P', j))
    code = lambda p: grid.get(p) or ''
    is_node = lambda p: code(p).startswith('S') or (code(p)[:1] in ('B', 'O') and len(ins[p]) > 1)
    edge_of = {}                           # out-term -> edge
    net = dict(edges=0, src=[], snk=[], split=[], merge=[])
    end_of = {}                            # edge -> ('node', tile) or ('snk', term)

    def walk(term):
        e = net['edges']
        net['edges'] += 1
        edge_of[term] = e
        while True:
            if term[0] == 'P':                      # leaves through an output port
                net['snk'].append(e)
                end_of[e] = ('snk', term)
                return e
            q = links[term[1]][1]
            if is_node(q):
                end_of[e] = ('node', q)
                return e
            assert len(outs[q]) == 1, 'a chain tile with %d outputs at %s' % (len(outs[q]), q)
            term = outs[q][0]

    for j, (p, k) in enumerate(terms):
        if k == 'in':
            # the input enters at p; if p is a node the edge has no belts, else follow p's output
            e = net['edges']
            if is_node(p):
                net['edges'] += 1
                end_of[e] = ('node', p)
            else:
                assert len(outs[p]) == 1
                e = walk(outs[p][0])
            net['src'].append(e)
            edge_of[('P', j)] = e
    node_tiles = [p for p in mod.cells if code(p) and is_node(p) and (ins[p] or outs[p])]   # idle pieces dropped
    for p in node_tiles:
        for t in outs[p]:
            walk(t)
    # in-edges of each node: the edges that end there
    node_in = {p: [] for p in node_tiles}
    for e, (kind, x) in end_of.items():
        if kind == 'node':
            node_in[x].append(e)
    for p in node_tiles:
        out_e = [edge_of[t] for t in outs[p]]
        if code(p).startswith('S'):
            assert len(node_in[p]) == 1, (p, code(p), node_in[p], ins[p])
            net['split'].append((node_in[p][0], out_e))
        else:
            assert len(out_e) == 1
            net['merge'].append((node_in[p], out_e[0]))
    return contract(net)


def contract(net):
    """Fold splitters with a single output into their edge (they pass items on like a belt) and renumber."""
    split = [list(x) for x in net['split']]
    alias = {}
    keep = []
    for a, b in split:
        if len(b) == 1:
            alias[b[0]] = a                 # out edge b is the same edge as in edge a
        else:
            keep.append((a, b))
    def root(e):
        while e in alias:
            e = alias[e]
        return e
    used = sorted({root(e) for e in range(net['edges'])} & (
        {root(e) for e in net['src'] + net['snk']} | {root(a) for a, b in keep} | {root(x) for a, b in keep for x in b}
        | {root(x) for a, b in net['merge'] for x in a} | {root(b) for a, b in net['merge']}))
    num = {e: i for i, e in enumerate(used)}
    r = lambda e: num[root(e)]
    return dict(edges=len(used), src=[r(e) for e in net['src']], snk=[r(e) for e in net['snk']],
                split=[(r(a), [r(x) for x in b]) for a, b in keep],
                merge=[([r(x) for x in a], r(b)) for a, b in net['merge']])


def _copy_window(win):
    import copy
    return copy.copy(win)


def build(net, win, assign=None, open_ends=False, cpmodel=None):
    """The placement model of net in win: Model(win, flows=False) plus edge labels.
    Every link carries its edge number in binary (k bits); rules are plain clauses.
    open_ends: every node j gets a presence literal mod.R[j] (pass them as assumptions). An absent node is not
    placed and its edges are open: a belt carrying an edge whose end node is absent may stop dead on any tile, one
    whose start node is absent may begin on any tile. Looser than the network, so a set of present nodes that is
    already infeasible (an assumption core) rules out every network that contains it.
    cpmodel: build on this CpModel stand-in instead (satnet.CnfModel writes the CNF directly)."""
    mod = Model(win, flows=False, cpmodel=cpmodel)
    m, X = mod.m, mod.X
    E = net['edges']
    k = max(1, (E - 1).bit_length())
    links = mod.links
    terms = _port_terms(mod, win)
    act, bits = {}, {}                                  # term -> active literal (or True), its label bits
    for i, (p, q, l, kind) in enumerate(links):
        act['L', i] = l
        bits['L', i] = [m.NewBoolVar('') for _ in range(k)]
    src, snk = net['src'], net['snk']
    PL = {}
    for j, (p, kind, l) in enumerate(terms):
        t = ('P', j)
        act[t] = l
        bits[t] = [m.NewBoolVar('') for _ in range(k)]
        vs = []
        for e in (src if kind == 'in' else snk):
            v = PL[t, e] = m.NewBoolVar('')
            vs.append(v)
            for b in range(k):                          # v -> bits spell e
                m.AddImplication(v, bits[t][b] if (e >> b) & 1 else bits[t][b].Not())
        m.Add(sum(vs) == (1 if l is True else l))
        if assign and kind == 'in' and p[1] in assign:  # a cube: this input row carries this src edge
            m.Add(PL[t, assign[p[1]]] == 1)
    for e in set(src) | set(snk):                       # every port edge used exactly once
        m.Add(sum(v for (t, e2), v in PL.items() if e2 == e) == 1)
    tin = {p: [('L', i) for i in mod.lin[p]] for p in mod.cells}
    tout = {p: [('L', i) for i in mod.lout[p]] for p in mod.cells}
    for j, (p, kind, l) in enumerate(terms):
        (tin if kind == 'in' else tout)[p].append(('P', j))

    def neg(conds):
        return [c.Not() for c in conds if c is not True]

    def same(conds, t, u):
        for b in range(k):
            m.AddBoolOr(neg(conds) + [bits[t][b].Not(), bits[u][b]])
            m.AddBoolOr(neg(conds) + [bits[t][b], bits[u][b].Not()])

    def member(conds, t, allowed):
        # forbid every value outside allowed with prefix cubes (high bit first): a prefix no allowed value starts
        # with is one short clause, so about k * len(allowed) clauses instead of 2^k (memory on 6+ rows)
        allowed = set(allowed)
        def rec(prefix, depth):
            b = k - 1 - depth
            for bit in (0, 1):
                pre = prefix + [(b, bit)]
                lo = sum(v << bb for bb, v in pre)
                hit = [a for a in allowed if all(((a >> bb) & 1) == v for bb, v in pre)]
                if not hit:
                    m.AddBoolOr(neg(conds) + [bits[t][bb].Not() if v else bits[t][bb] for bb, v in pre])
                elif depth + 1 < k:
                    rec(pre, depth + 1)
        rec([], 0)

    def differ(conds, t, u, values):
        for v in values:
            m.AddBoolOr(neg(conds) + [x for b in range(k) for x in
                                      ((bits[t][b].Not(), bits[u][b].Not()) if (v >> b) & 1 else (bits[t][b], bits[u][b]))])

    for t, a in act.items():                            # unused links: bits 0 (no empty-slot duplicates)
        if a is not True:
            for x in bits[t]:
                m.AddImplication(a.Not(), x.Not())
    nact = lambda ts: sum(1 if act[t] is True else act[t] for t in ts)
    A = {}
    nodes = [('S', [a], list(b)) for a, b in net['split']] + [('M', list(a), [b]) for a, b in net['merge']]
    R, IS, cons, prod = {}, {}, {}, {}
    if open_ends:
        R = {j: m.NewBoolVar('r%d' % j) for j in range(len(nodes))}
        for j, (kind, ins_e, outs_e) in enumerate(nodes):
            for e in ins_e:
                cons[e] = j
            for e in outs_e:
                prod[e] = j

    def is_e(t, e):                                     # literal: term t carries edge e (bits spell e)
        if (t, e) not in IS:
            v = IS[t, e] = m.NewBoolVar('')
            lits = [bits[t][b] if (e >> b) & 1 else bits[t][b].Not() for b in range(k)]
            for x in lits:
                m.AddImplication(v, x)
            m.AddBoolOr([x.Not() for x in lits] + [v])
        return IS[t, e]
    for p in mod.cells:
        sp = [X[p, 'S%d' % o] for o in range(4)]
        bl = [X[p, 'B%d' % o] for o in range(4)]
        for j, (kind, ins_e, outs_e) in enumerate(nodes):
            v = A[p, j] = m.NewBoolVar('')
            ol = [X[p, 'O%d' % o] for o in range(4) if (p, 'O%d' % o) in X]
            m.AddBoolOr(sp if kind == 'S' else bl + ol).OnlyEnforceIf(v)
            m.Add(nact(tin[p]) == len(ins_e)).OnlyEnforceIf(v)
            m.Add(nact(tout[p]) == len(outs_e)).OnlyEnforceIf(v)
            for t in tin[p]:
                member([v, act[t]], t, set(ins_e))
            for t in tout[p]:
                member([v, act[t]], t, set(outs_e))
            # each of the node's edges once: a splitter's outputs (a merge's inputs) carry different edges
            many = tout[p] if kind == 'S' else tin[p]
            for x in range(len(many)):
                for y in range(x + 1, len(many)):
                    differ([v, act[many[x]], act[many[y]]], many[x], many[y], outs_e if kind == 'S' else ins_e)
        msum = sum(A[p, j] for j, n in enumerate(nodes) if n[0] == 'M')
        ssum = sum(A[p, j] for j, n in enumerate(nodes) if n[0] == 'S')
        # a belt that is not a merge node, a splitter with one output, or an underground end: one input, passes
        # its edge on
        plain = m.NewBoolVar('')
        others = bl + sp + [X[p, kk + str(o)] for kk in 'IO' for o in range(4) if (p, kk + str(o)) in X]
        if not open_ends:
            m.Add(plain + msum + ssum == sum(others))
            m.Add(nact(tin[p]) == 1).OnlyEnforceIf(plain)
            m.Add(nact(tout[p]) == 1).OnlyEnforceIf(plain)
        else:                                           # pass on, dead end (1 in, 0 out) or fresh start (0 in, 1 out)
            dead, start = m.NewBoolVar(''), m.NewBoolVar('')
            m.Add(plain + dead + start + msum + ssum == sum(others))
            for v, a, b in ((plain, 1, 1), (dead, 1, 0), (start, 0, 1)):
                m.Add(nact(tin[p]) == a).OnlyEnforceIf(v)
                m.Add(nact(tout[p]) == b).OnlyEnforceIf(v)
            for e in range(E):                          # only an edge whose end (start) node is absent
                for t in tin[p]:
                    m.AddBoolOr([dead.Not(), act[t].Not() if act[t] is not True else dead.Not(), is_e(t, e).Not()]
                                + ([R[cons[e]].Not()] if e in cons else []))
                for u in tout[p]:
                    m.AddBoolOr([start.Not(), act[u].Not() if act[u] is not True else start.Not(), is_e(u, e).Not()]
                                + ([R[prod[e]].Not()] if e in prod else []))
        for t in tin[p]:
            for u in tout[p]:
                same([plain, act[t], act[u]], t, u)
    for j in range(len(nodes)):
        m.Add(sum(A[p, j] for p in mod.cells) == (R[j] if open_ends else 1))
    if not assign:
        _mirror_break(m, A, nodes, win, mod)
    from .handrules import net_rules
    net_rules(mod, win, nodes, A, src, snk)
    mod.A, mod.bits, mod.R = A, bits, R
    return mod


def _mirror_break(m, A, nodes, win, mod):
    """Top/bottom mirror symmetry break (NETPLACE_MIRROR=1). The game is mirror symmetric and ports are
    interchangeable, so the mirror image of a layout of net is again a layout of net when the window's port set is
    mirror symmetric. Any layout or its mirror has the chosen node in the top half (middle row allowed), so asking
    for that keeps one of each pair: sound for proofs."""
    import os
    if os.environ.get('NETPLACE_MIRROR', '0') != '1' or win.blocked or getattr(win, 'port_options', None):
        return
    H = win.H
    flip = {0: 2, 2: 0, 1: 1, 3: 3}
    ports = {(p, d) for (p, d) in win.ports}
    if {((p[0], H - 1 - p[1]), flip[d]) for (p, d) in ports} != ports:
        return
    # the node with the most freedom: a 2-way splitter if any (3-way ones are pinned to middle rows anyway)
    cand = [j for j, n in enumerate(nodes) if n[0] == 'S' and len(n[2]) == 2] or list(range(len(nodes)))
    j0 = cand[0]
    for p in mod.cells:
        if 2 * p[1] > H - 1:
            m.Add(A[p, j0] == 0)


def build1(net, win):
    """Same rules as build(), one-hot edge labels instead of binary bits: one boolean per (link, edge). Membership is
    one clause per (node, tile, link) and 'outputs differ' is node-free (no tile may send or take one edge twice),
    so the model stays small for 6+ rows (the binary model ran out of memory on a 6:6 at 27x6)."""
    mod = Model(win, flows=False)
    m, X = mod.m, mod.X
    E = net['edges']
    links = mod.links
    terms = _port_terms(mod, win)
    act, L = {}, {}
    for i, (p, q, l, kind) in enumerate(links):
        act['L', i] = l
    for j, (p, kind, l) in enumerate(terms):
        act['P', j] = l
    src, snk = set(net['src']), set(net['snk'])
    port_ok = {}
    for j, (p, kind, l) in enumerate(terms):
        port_ok['P', j] = src if kind == 'in' else snk
    for t, l in act.items():
        allowed = port_ok.get(t, range(E))
        L[t] = {e: m.NewBoolVar('') for e in allowed}
        m.Add(sum(L[t].values()) == (1 if l is True else l))
    for e in src | snk:                                  # every port edge used exactly once
        m.Add(sum(L[t][e] for t in L if t[0] == 'P' and e in L[t]) == 1)
    tin = {p: [('L', i) for i in mod.lin[p]] for p in mod.cells}
    tout = {p: [('L', i) for i in mod.lout[p]] for p in mod.cells}
    for j, (p, kind, l) in enumerate(terms):
        (tin if kind == 'in' else tout)[p].append(('P', j))
    lit = lambda t, e: L[t].get(e)
    nact = lambda ts: sum(1 if act[t] is True else act[t] for t in ts)
    for p in mod.cells:                                  # no tile sends or takes one edge twice
        for ts in (tin[p], tout[p]):
            for e in range(E):
                vs = [lit(t, e) for t in ts if lit(t, e) is not None]
                if len(vs) > 1:
                    m.AddAtMostOne(vs)
    A = {}
    nodes = [('S', [a], list(b)) for a, b in net['split']] + [('M', list(a), [b]) for a, b in net['merge']]
    for p in mod.cells:
        sp = [X[p, 'S%d' % o] for o in range(4)]
        bl = [X[p, 'B%d' % o] for o in range(4)]
        for j, (kind, ins_e, outs_e) in enumerate(nodes):
            v = A[p, j] = m.NewBoolVar('')
            ol = [X[p, 'O%d' % o] for o in range(4) if (p, 'O%d' % o) in X]
            m.AddBoolOr(sp if kind == 'S' else bl + ol).OnlyEnforceIf(v)
            m.Add(nact(tin[p]) == len(ins_e)).OnlyEnforceIf(v)
            m.Add(nact(tout[p]) == len(outs_e)).OnlyEnforceIf(v)
            for ts, es in ((tin[p], ins_e), (tout[p], outs_e)):
                for t in ts:
                    ok = [lit(t, e) for e in es if lit(t, e) is not None]
                    cond = [v.Not()] + ([act[t].Not()] if act[t] is not True else [])
                    m.AddBoolOr(cond + ok)
        msum = sum(A[p, j] for j, n in enumerate(nodes) if n[0] == 'M')
        ssum = sum(A[p, j] for j, n in enumerate(nodes) if n[0] == 'S')
        plain = m.NewBoolVar('')
        others = bl + sp + [X[p, kk + str(o)] for kk in 'IO' for o in range(4) if (p, kk + str(o)) in X]
        m.Add(plain + msum + ssum == sum(others))
        m.Add(nact(tin[p]) == 1).OnlyEnforceIf(plain)
        m.Add(nact(tout[p]) == 1).OnlyEnforceIf(plain)
        # a plain tile passes its edge on: tile edge vars T[e] tie its one input and one output
        T = {e: m.NewBoolVar('') for e in range(E)}
        m.Add(sum(T.values()) == 1).OnlyEnforceIf(plain)
        for t in tin[p] + tout[p]:
            for e in range(E):
                x = lit(t, e)
                if x is None:
                    continue
                cond = [plain.Not()] + ([act[t].Not()] if act[t] is not True else [])
                m.AddBoolOr(cond + [x.Not(), T[e]])
                m.AddBoolOr(cond + [x, T[e].Not()])
    for j in range(len(nodes)):
        m.Add(sum(A[p, j] for p in mod.cells) == 1)
    from .handrules import net_rules
    net_rules(mod, win, nodes, A, src, snk)
    mod.A, mod.L = A, L
    return mod


def shares(net):
    """For every src edge, the share of it that reaches each snk edge (exact fractions)."""
    from fractions import Fraction as F
    out = []
    order = {e: i for i, e in enumerate(net['snk'])}
    for s0 in net['src']:
        flow = [F(0)] * net['edges']
        for _ in range(4 * net['edges'] + 50):       # loops converge only in the limit; enough for the check
            new = [F(0)] * net['edges']
            new[s0] = F(1)
            for a, b in net['split']:
                for x in b:
                    new[x] += flow[a] / len(b)
            for a, b in net['merge']:
                new[b] += sum(flow[x] for x in a)
            flow = new
        out.append([flow[e] for e in net['snk']])
    return out


def flows_exact(net):
    """Exact steady-state flow of every edge as a vector over inputs (Fractions, solved, so loops are exact).
    Raises if the system is singular (a closed ring)."""
    from fractions import Fraction as F
    E, n = net['edges'], len(net['src'])
    # x_e = [e is src_i] + sum over producers: splitter (a, bs) gives x_a / len(bs) to each b; merge gives sum
    A = [[F(0)] * E for _ in range(E)]
    for e in range(E):
        A[e][e] = F(1)
    for a, bs in net['split']:
        for b in bs:
            A[b][a] -= F(1, len(bs))
    for as_, b in net['merge']:
        for a in as_:
            A[b][a] -= F(1)
    B = [[F(1) if net['src'][i] == e else F(0) for i in range(n)] for e in range(E)]
    M = [A[r] + B[r] for r in range(E)]
    for c in range(E):
        piv = next(r for r in range(c, E) if M[r][c] != 0)
        M[c], M[piv] = M[piv], M[c]
        pv = M[c][c]
        M[c] = [v / pv for v in M[c]]
        for r in range(E):
            if r != c and M[r][c] != 0:
                f = M[r][c]
                M[r] = [a - f * b for a, b in zip(M[r], M[c])]
    return [tuple(M[e][E:]) for e in range(E)]


def classify(net):
    """Edges grouped by mixture: cls[e] = class id, vecs[c] = flow vector, types = {(kind, ins, outs): count}
    with ins/outs sorted class tuples. Input classes are unit vectors, output classes all the uniform 1/n."""
    fl = flows_exact(net)
    vecs, cls = [], []
    for v in fl:
        if v not in vecs:
            vecs.append(v)
        cls.append(vecs.index(v))
    types = {}
    for a, bs in net['split']:
        t = ('S', (cls[a],), tuple(sorted(cls[b] for b in bs)))
        types[t] = types.get(t, 0) + 1
    for as_, b in net['merge']:
        t = ('M', tuple(sorted(cls[a] for a in as_)), (cls[b],))
        types[t] = types.get(t, 0) + 1
    return dict(vecs=vecs, cls=cls, types=types)


def build_cls(net, win, assign=None):
    """Like build(), but links carry the MIX they hold (flow class) instead of the edge: belts with the same mix
    share a label, nodes are typed by the mixes they take and give, and only the count of each node type is
    fixed. A relaxation of build(): every layout of net is a layout here, so INFEASIBLE here covers net and every
    network with the same typed nodes. A FEASIBLE layout must still be checked (extract + exact shares): a
    closed ring could hold mixes that the real layout never gets."""
    C = classify(net)
    cls, types = C['cls'], list(C['types'].items())
    nc = len(C['vecs'])
    mod = Model(win, flows=False)
    m, X = mod.m, mod.X
    k = max(1, (nc - 1).bit_length())
    links = mod.links
    terms = _port_terms(mod, win)
    act, bits = {}, {}
    for i, (p, q, l, kind) in enumerate(links):
        act['L', i] = l
        bits['L', i] = [m.NewBoolVar('') for _ in range(k)]
    src_c = [cls[e] for e in net['src']]
    out_c = cls[net['snk'][0]]
    assert all(cls[e] == out_c for e in net['snk'])
    PL = {}
    for j, (p, kind, l) in enumerate(terms):
        t = ('P', j)
        act[t] = l
        bits[t] = [m.NewBoolVar('') for _ in range(k)]
        if kind == 'out':
            for b in range(k):
                lit = bits[t][b] if (out_c >> b) & 1 else bits[t][b].Not()
                if l is True:
                    m.AddBoolOr([lit])
                else:
                    m.AddImplication(l, lit)
            continue
        vs = []
        for i, c in enumerate(src_c):
            v = PL[t, i] = m.NewBoolVar('')
            vs.append(v)
            for b in range(k):
                m.AddImplication(v, bits[t][b] if (c >> b) & 1 else bits[t][b].Not())
        m.Add(sum(vs) == (1 if l is True else l))
        if assign and p[1] in assign:
            m.Add(PL[t, net['src'].index(assign[p[1]])] == 1)
    for i in range(len(src_c)):
        m.Add(sum(v for (t, i2), v in PL.items() if i2 == i) == 1)
    tin = {p: [('L', i) for i in mod.lin[p]] for p in mod.cells}
    tout = {p: [('L', i) for i in mod.lout[p]] for p in mod.cells}
    for j, (p, kind, l) in enumerate(terms):
        (tin if kind == 'in' else tout)[p].append(('P', j))

    def neg(conds):
        return [c.Not() for c in conds if c is not True]

    def same(conds, t, u):
        for b in range(k):
            m.AddBoolOr(neg(conds) + [bits[t][b].Not(), bits[u][b]])
            m.AddBoolOr(neg(conds) + [bits[t][b], bits[u][b].Not()])

    def member(conds, t, allowed):
        allowed = set(allowed)
        def rec(prefix, depth):
            b = k - 1 - depth
            for bit in (0, 1):
                pre = prefix + [(b, bit)]
                hit = [a for a in allowed if all(((a >> bb) & 1) == v for bb, v in pre)]
                if not hit:
                    m.AddBoolOr(neg(conds) + [bits[t][bb].Not() if v else bits[t][bb] for bb, v in pre])
                elif depth + 1 < k:
                    rec(pre, depth + 1)
        rec([], 0)

    IS = {}
    def is_c(t, c):                                     # literal: term t is active and carries class c
        if (t, c) not in IS:
            v = IS[t, c] = m.NewBoolVar('')
            lits = [bits[t][b] if (c >> b) & 1 else bits[t][b].Not() for b in range(k)]
            a = act[t]
            for x in lits:
                m.AddImplication(v, x)
            if a is not True:
                m.AddImplication(v, a)
            m.AddBoolOr([x.Not() for x in lits] + ([a.Not()] if a is not True else []) + [v])
        return IS[t, c]

    for t, a in act.items():                            # an unused link carries no label: its bits are 0, so
        if a is not True:                               # the solver never tells apart two empty slots
            for x in bits[t]:
                m.AddImplication(a.Not(), x.Not())
    nact = lambda ts: sum(1 if act[t] is True else act[t] for t in ts)
    A = {}
    for p in mod.cells:
        sp = [X[p, 'S%d' % o] for o in range(4)]
        bl = [X[p, 'B%d' % o] for o in range(4)]
        for j, ((kind, ins_c, outs_c), cnt) in enumerate(types):
            v = A[p, j] = m.NewBoolVar('')
            ol = [X[p, 'O%d' % o] for o in range(4) if (p, 'O%d' % o) in X]
            m.AddBoolOr(sp if kind == 'S' else bl + ol).OnlyEnforceIf(v)
            m.Add(nact(tin[p]) == len(ins_c)).OnlyEnforceIf(v)
            m.Add(nact(tout[p]) == len(outs_c)).OnlyEnforceIf(v)
            for side, want in ((tin[p], ins_c), (tout[p], outs_c)):
                for t in side:
                    member([v, act[t]], t, set(want))
                if len(set(want)) > 1:                  # a mix of classes: each class as often as the type says
                    for c in set(want):
                        m.Add(sum(is_c(t, c) for t in side) == want.count(c)).OnlyEnforceIf(v)
        msum = sum(A[p, j] for j, (ty, _) in enumerate(types) if ty[0] == 'M')
        ssum = sum(A[p, j] for j, (ty, _) in enumerate(types) if ty[0] == 'S')
        plain = m.NewBoolVar('')
        others = bl + sp + [X[p, kk + str(o)] for kk in 'IO' for o in range(4) if (p, kk + str(o)) in X]
        m.Add(plain + msum + ssum == sum(others))
        m.Add(nact(tin[p]) == 1).OnlyEnforceIf(plain)
        m.Add(nact(tout[p]) == 1).OnlyEnforceIf(plain)
        for t in tin[p]:
            for u in tout[p]:
                same([plain, act[t], act[u]], t, u)
    for j, (ty, cnt) in enumerate(types):
        m.Add(sum(A[p, j] for p in mod.cells) == cnt)
    from .handrules import net_rules
    net_rules(mod, win, [(ty[0], list(ty[1]), list(ty[2])) for ty, c in types], A, set(src_c), {out_c},
              counts=[c for ty, c in types])
    mod.A, mod.bits, mod.classes = A, bits, C
    return mod


def build_fold(k, tgt, n, m, win):
    """Folded-merge placement model of one census network (RESEARCH 18.M (d)): k = splitter arities, tgt = the target
    of every arc in queue order (the n inputs, then each splitter's k_j slots; j < S is splitter j's back, S + b is
    output b). Links carry the SINK their flow folds into (a splitter j or an output S + b), not an edge, so merges
    need no explicit nodes and every merge order is covered at once.
      - census splitter j: one S tile; its input carries label j; among its outputs each target label occurs as often
        as in the census, and an output may also carry j itself (a slot into its own back: the census counts that
        splitter with the smaller arity);
      - every other piece (belt, tunnel end, or a splitter acting as a belt or whose outputs all reach one sink, both
        of which the census folds away): at least one active input and output, all with one label;
      - input ports carry the targets of the inputs, output ports the labels S + b, each exactly once.
    Every layout of the network (any merge order, unreached pieces removed) is a layout here, so INFEASIBLE covers
    every merge order in this window. There is no distinct-labels rule: two slots of one splitter may share a sink.
    A FEASIBLE layout must still be checked (place_fold: extract, census comparison, exact flows): a label ring may
    never drain."""
    S = len(k)
    slots, pos = [], n
    for j in range(S):
        slots.append(tgt[pos:pos + k[j]])
        pos += k[j]
    lab = lambda x: x                                   # labels: splitter j -> j, output b -> S + b (= census code)
    mod = Model(win, flows=False)
    mm, X = mod.m, mod.X
    nb = max(1, (S + m - 1).bit_length())
    terms = _port_terms(mod, win)
    act, bits = {}, {}
    for i, (p, q, l, kind) in enumerate(mod.links):
        act['L', i] = l
        bits['L', i] = [mm.NewBoolVar('') for _ in range(nb)]

    def spell(v, t, c):
        for b in range(nb):
            mm.AddImplication(v, bits[t][b] if (c >> b) & 1 else bits[t][b].Not())
    PL = {}
    for jt, (p, kind, l) in enumerate(terms):
        t = ('P', jt)
        act[t] = l
        bits[t] = [mm.NewBoolVar('') for _ in range(nb)]
        want = [lab(tgt[i]) for i in range(n)] if kind == 'in' else [S + b for b in range(m)]
        vs = []
        for i, c in enumerate(want):
            v = PL[kind, t, i] = mm.NewBoolVar('')
            vs.append(v)
            spell(v, t, c)
        mm.Add(sum(vs) == (1 if l is True else l))
    for kind, cnt in (('in', n), ('out', m)):
        for i in range(cnt):
            mm.Add(sum(v for (kd, t, i2), v in PL.items() if kd == kind and i2 == i) == 1)
    tin = {p: [('L', i) for i in mod.lin[p]] for p in mod.cells}
    tout = {p: [('L', i) for i in mod.lout[p]] for p in mod.cells}
    for jt, (p, kind, l) in enumerate(terms):
        (tin if kind == 'in' else tout)[p].append(('P', jt))

    def neg(conds):
        return [c.Not() for c in conds if c is not True]

    def same(conds, t, u):
        for b in range(nb):
            mm.AddBoolOr(neg(conds) + [bits[t][b].Not(), bits[u][b]])
            mm.AddBoolOr(neg(conds) + [bits[t][b], bits[u][b].Not()])

    def member(conds, t, allowed):
        def rec(prefix, depth):
            b = nb - 1 - depth
            for bit in (0, 1):
                pre = prefix + [(b, bit)]
                hit = [a for a in allowed if all(((a >> bb) & 1) == v for bb, v in pre)]
                if not hit:
                    mm.AddBoolOr(neg(conds) + [bits[t][bb].Not() if v else bits[t][bb] for bb, v in pre])
                elif depth + 1 < nb:
                    rec(pre, depth + 1)
        rec([], 0)
    IS = {}

    def is_c(t, c):                                     # literal: term t is active and carries label c
        if (t, c) not in IS:
            v = IS[t, c] = mm.NewBoolVar('')
            lits = [bits[t][b] if (c >> b) & 1 else bits[t][b].Not() for b in range(nb)]
            a = act[t]
            for x in lits:
                mm.AddImplication(v, x)
            if a is not True:
                mm.AddImplication(v, a)
            mm.AddBoolOr([x.Not() for x in lits] + ([a.Not()] if a is not True else []) + [v])
        return IS[t, c]
    for t, a in act.items():                            # an unused link carries no label
        if a is not True:
            for x in bits[t]:
                mm.AddImplication(a.Not(), x.Not())
    nact = lambda ts: sum(1 if act[t] is True else act[t] for t in ts)
    h = {t: mm.NewIntVar(0, len(act), '') for t in act}   # a term's distance to its label's sink
    A = {}
    for p in mod.cells:
        sp = [X[p, 'S%d' % o] for o in range(4)]
        for j in range(S):
            v = A[p, j] = mm.NewBoolVar('')
            mm.AddBoolOr(sp).OnlyEnforceIf(v)
            mm.Add(nact(tin[p]) == 1).OnlyEnforceIf(v)
            for t in tin[p]:
                member([v, act[t]], t, {j})
            tg = {lab(x) for x in slots[j]}
            for t in tout[p]:
                member([v, act[t]], t, tg | {j})
            for c in tg:
                mm.Add(sum(is_c(t, c) for t in tout[p]) == sum(1 for x in slots[j] if lab(x) == c)).OnlyEnforceIf(v)
        plain = mm.NewBoolVar('')
        others = [X[p, kk + str(o)] for kk in 'BSIO' for o in range(4) if (p, kk + str(o)) in X]
        mm.Add(plain + sum(A[p, j] for j in range(S)) == sum(others))
        mm.Add(nact(tin[p]) >= 1).OnlyEnforceIf(plain)
        mm.Add(nact(tout[p]) >= 1).OnlyEnforceIf(plain)
        ts = tin[p] + tout[p]
        for x in range(len(ts)):                        # any two active terms of a plain piece carry one label
            for y in range(x + 1, len(ts)):
                same([plain, act[ts[x]], act[ts[y]]], ts[x], ts[y])
        for t in tin[p]:                                # drain: an active input of a plain piece passes its label to an
            if act[t] is False:                         # output nearer the label's sink (h: a shortest path to the sink
                continue                                # falls by one per piece), so no label ring that never drains
            zs = []
            for u in tout[p]:
                if act[u] is False:
                    continue
                z = mm.NewBoolVar('')
                if act[u] is not True:
                    mm.AddImplication(z, act[u])
                mm.Add(h[u] < h[t]).OnlyEnforceIf(z)
                zs.append(z)
            mm.AddBoolOr(zs + neg([plain, act[t]]))
    for j in range(S):
        mm.Add(sum(A[p, j] for p in mod.cells) == 1)
    mod.A, mod.bits = A, bits
    return mod


def census_key(n, m, k, tgt, limit=8):
    """A canonical form of a census network (relabel inputs, splitters, outputs), or None when S > limit."""
    import itertools
    S = len(k)
    if S > limit:
        return None
    src = [('I', i) for i in range(n)] + [('S', j) for j in range(S) for _ in range(k[j])]
    snk = lambda x: ('S', x) if x < S else ('O', x - S)
    arcs = [(a, snk(x)) for a, x in zip(src, tgt)]
    best = None
    for ps in itertools.permutations(range(S)):
        kk = tuple(k[ps.index(j)] for j in range(S))
        for po in itertools.permutations(range(m)):
            f = lambda v: ('I',) if v[0] == 'I' else ('S', ps[v[1]]) if v[0] == 'S' else ('O', po[v[1]])
            key = (kk, tuple(sorted((f(a), f(b)) for a, b in arcs)))
            if best is None or key < best:
                best = key
    return best


def census_of(net, n, m):
    """The census network (k, tgt) of a netplace network: merges folded into their sinks; None if degenerate."""
    S = len(net['split'])
    cons = {}
    for j, (a, bs) in enumerate(net['split']):
        cons[a] = ('S', j)
    for ins, out in net['merge']:
        for e in ins:
            cons[e] = ('M', out)
    for b, e in enumerate(net['snk']):
        cons[e] = ('O', b)

    def sink(e):
        seen = set()
        while cons.get(e, (None,))[0] == 'M':
            if e in seen:
                return None
            seen.add(e)
            e = cons[e][1]
        c = cons.get(e)
        return None if c is None else c[1] if c[0] == 'S' else S + c[1]
    k = [len(bs) for a, bs in net['split']]
    tgt = [sink(e) for e in net['src']] + [sink(e) for a, bs in net['split'] for e in bs]
    return None if None in tgt else (k, tgt)


def place_fold(k, tgt, n, m, win, timeout=60, workers=1):
    """Is there a layout of census network (k, tgt) in win, under any merge order? FEASIBLE results are re-checked:
    valid (check_layout: exact balance) and same_network (census of the extracted layout, None above 8 splitters)."""
    t0 = time.time()
    mod = build_fold(k, tgt, n, m, win)
    sv = cp_model.CpSolver()
    sv.parameters.max_time_in_seconds = timeout
    sv.parameters.num_workers = workers
    st = sv.Solve(mod.m)
    res = dict(status=sv.StatusName(st), time=time.time() - t0)
    if st in (cp_model.OPTIMAL, cp_model.FEASIBLE):
        res['grid'] = mod.grid(sv)
        res['valid'] = check_layout(res['grid'], win, n)
        try:
            got = census_of(extract(res['grid'], win), n, m)
            want = census_key(n, m, k, tgt)
            res['same_network'] = None if want is None else got is not None and census_key(n, m, *got) == want
        except AssertionError as e:
            res['same_network'], res['extract_error'] = False, str(e)
    return res


def check_layout(grid, win, n):
    """Does a finished layout balance n:n exactly? (extract its network, exact flows, every output 1/n of every
    input). False on closed rings, wrong mixes or anything extract can't read."""
    from fractions import Fraction as F
    try:
        got = extract(grid, win)
        fl = flows_exact(got)
    except Exception:
        return False
    return all(fl[e] == tuple([F(1, n)] * n) for e in got['snk']) and len(got['src']) == n


def place(net, win, timeout=60, workers=1, engine='cpsat', onehot=None, assign=None, classes=None):
    """Is there a layout of net in win? Returns dict(status, time, grid?, same_network?).
    A found layout is read back with extract() and its network compared with net.
    engine: 'cpsat' (default), 'kissat' (direct CNF, satnet.py; also NETPLACE_ENGINE=kissat, seeds tried in turn
    from NETPLACE_SEEDS='0,1,..'), or a cnf.solve engine name (CP-SAT proto translated to CNF)."""
    import os
    if onehot is None:
        onehot = os.environ.get('NETPLACE_ONEHOT', '0') == '1'
    if classes is None:
        classes = os.environ.get('NETPLACE_CLASSES', '0') == '1'
    if classes:
        t0 = time.time()
        mod = build_cls(net, win, assign)
        if _mono_on():
            mono_west(mod)
        sv = cp_model.CpSolver()
        sv.parameters.max_time_in_seconds = timeout
        sv.parameters.num_workers = workers
        st = sv.Solve(mod.m)
        res = dict(status=sv.StatusName(st), time=time.time() - t0, classes=len(mod.classes['vecs']))
        if _mono_on():
            res['restricted'] = 'mono'
        if st in (cp_model.OPTIMAL, cp_model.FEASIBLE):
            res['grid'] = mod.grid(sv)
            res['valid'] = check_layout(res['grid'], win, len(net['src']))
        return res
    if engine == 'cpsat' and os.environ.get('NETPLACE_ENGINE'):
        engine = os.environ['NETPLACE_ENGINE']
    if engine == 'kissat' and not onehot:
        # direct CNF + kissat (satnet.py): same rules, no CP-SAT; a find is checked exactly (status BADMODEL if not)
        from . import satnet
        seeds = tuple(int(x) for x in os.environ.get('NETPLACE_SEEDS', '0').split(','))
        res = satnet.place(net, win, timeout=timeout, seeds=seeds, restrict=('mono',) if _mono_on() else (),
                           assign=assign)
        res.pop('restricted', None)
    else:
        res = _place(net, win, timeout, workers, engine, onehot, assign)
    if _mono_on():
        res['restricted'] = 'mono'      # INFEASIBLE here is not a proof
    if 'grid' in res:
        try:
            got = extract(res['grid'], win)
            res['same_network'] = (got['edges'], len(got['split']), len(got['merge'])) == \
                (net['edges'], len(net['split']), len(net['merge']))
        except AssertionError as e:
            res['same_network'] = False
            res['extract_error'] = str(e)
    return res


def _mono_on():
    import os
    return os.environ.get('NETPLACE_MONO', '0') == '1'


def mono_west(mod):
    """A RESTRICTION (NETPLACE_MONO=1), not a proof rule: no piece that pushes east (no B3/I3/O3/S3, no splitter
    facing N or S, whose side output points east). Many west-flowing layouts have this form, so it is a quick first
    pass for finding layouts; INFEASIBLE under it proves nothing."""
    for (p, code), v in list(mod.X.items()):
        if code in ('B3', 'I3', 'O3', 'S3', 'S0', 'S2'):
            mod.m.Add(v == 0)


def _place(net, win, timeout, workers, engine, onehot=False, assign=None):
    t0 = time.time()
    mod = build1(net, win) if onehot else build(net, win, assign)
    if _mono_on():
        mono_west(mod)
    if engine == 'cpsat':
        sv = cp_model.CpSolver()
        sv.parameters.max_time_in_seconds = timeout
        sv.parameters.num_workers = workers
        st = sv.Solve(mod.m)
        res = dict(status=sv.StatusName(st), time=time.time() - t0)
        if st in (cp_model.OPTIMAL, cp_model.FEASIBLE):
            res['grid'] = mod.grid(sv)
        return res
    from . import cnf
    return cnf.solve(mod, engine=engine, timeout=timeout)


def input_cubes(net, rows):
    """Cubes for cube-and-conquer: which input row carries which src edge, one per orbit of the network's
    automorphisms (relabellings that keep the network the same give the same placement problem)."""
    import itertools
    import networkx as nx
    from networkx.algorithms.isomorphism import DiGraphMatcher
    g = nx.DiGraph()
    head, tail = {}, {}
    for k, a in enumerate(net['src']):
        g.add_node(('i', a), t='in'); head[a] = ('i', a)
    for k, b in enumerate(net['snk']):
        g.add_node(('o', k), t='out'); tail[b] = ('o', k)
    for j, (a, bs) in enumerate(net['split']):
        g.add_node(('s', j), t='s%d' % len(bs)); tail[a] = ('s', j)
        for x in bs:
            head[x] = ('s', j)
    for j, (as_, b) in enumerate(net['merge']):
        g.add_node(('m', j), t='m'); head[b] = ('m', j)
        for x in as_:
            tail[x] = ('m', j)
    mult = {}
    for e in range(net['edges']):
        mult[head[e], tail[e]] = mult.get((head[e], tail[e]), 0) + 1
    for (u, v), c in mult.items():
        g.add_edge(u, v, c=c)
    gm = DiGraphMatcher(g, g, node_match=lambda a, b: a['t'] == b['t'], edge_match=lambda a, b: a['c'] == b['c'])
    perms = []
    for iso in gm.isomorphisms_iter():
        perms.append({a: iso[('i', a)][1] for a in net['src']})
        if len(perms) > 5000:
            break
    seen, cubes = set(), []
    for order in itertools.permutations(net['src']):
        key = tuple(order)
        if key in seen:
            continue
        for pm in perms:
            seen.add(tuple(pm[a] for a in order))
        cubes.append(dict(zip(rows, order)))
    return cubes
