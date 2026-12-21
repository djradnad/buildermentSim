"""Shared helpers for the own-solver test set: spec windows, JSON export, exact re-check of any grid.

A spec here is a model.Window with pinned ports (no free positions). JSON spec format (what the own solver reads):
  {"name", "W", "H", "D", "ncom",
   "ports": [[x, y, d, "in"|"out", [units per commodity]], ...],   d = direction pointing OUT of the window
   "fixed": [[x, y, "B1"|"S?"|".."|null], ...],                    tiles forced (S?: any direction; ".."/null: empty)
   "machines": [{"bid", "count", "need": [units], "make": [units], "rots": null|[o]}, ...],   optional
   "closed_edges": false}                                           optional
D units = one full belt. Every port sits on the window edge; other edges have nothing outside.
"""
import copy
import json
import os
import sys
from fractions import Fraction

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, ROOT)

from bmsolver.model import Window          # noqa: E402
from bmsolver.design import Design, flows   # noqa: E402
from bmsolver import spec as S              # noqa: E402
from bmsolver.pieces import opposite        # noqa: E402

SIDE_OF_OUTDIR = {0: 'N', 1: 'W', 2: 'S', 3: 'E'}


def balancer_window(n, m, W, H, in_rows, out_rows, mix=True, rates=None):
    """n inputs on E at rows in_rows, m outputs on W at rows out_rows (pinned)."""
    sp = S.Spec([S.Group('E', n, positions=in_rows, rate=None if rates is None else rates)],
                [S.Group('W', m, positions=out_rows)], mix=mix)
    win = sp.window(W, H)
    win.name = '%d:%d%s %dx%d in%s out%s' % (n, m, '' if mix else 'u', W, H, list(in_rows), list(out_rows))
    return win


def mixer32_window(W, H=4):
    """john's 3:2 pure-leftover mixer: inputs E rows 2,3 (A, B full belts); outputs W rows 1,2,3 =
    3/5A+2/5B, 2/5A, 3/5B."""
    D = 60
    win = Window(W, H, 2, D)
    win.ports[((W - 1, 2), 3)] = ('in', [60, 0])
    win.ports[((W - 1, 3), 3)] = ('in', [0, 60])
    win.ports[((0, 1), 1)] = ('out', [36, 24])
    win.ports[((0, 2), 1)] = ('out', [24, 0])
    win.ports[((0, 3), 1)] = ('out', [0, 36])
    win.name = 'mix3:2 %dx%d' % (W, H)
    return win


def needed_unit_mult(design, ins, D, ncom, rates):
    """Smallest u so that every per-commodity flow on every link of the design is a whole number of D*u units."""
    import math
    src = {}
    for i, (p, d) in enumerate(ins):
        v = [Fraction(0)] * ncom
        v[i if ncom > 1 else 0] = Fraction(rates[i])
        src[p] = [a + b for a, b in zip(src.get(p, [0] * ncom), v)]
    inflow, drained = flows(design, src, set())
    nout = {p: 0 for p in design.tiles}
    for p, q, k in design.links():
        nout[p] += 1
    den = 1
    for p, v in inflow.items():
        k = nout[p] if design.tiles[p][0] == 'S' and nout[p] else 1
        for x in v:
            den = math.lcm(den, (x * D).denominator, (x * D / k).denominator)
    return den


def window_of_design(design, ins, outs, mix):
    """Pinned window for a finished design (normalized to 0,0). ins: [(tile, dir items move)], outs: [(tile, dir)].
    Ports grouped per side in lane order; rates default (as full as outputs allow)."""
    W, H = design.size
    def grp(lst, inp):
        sides = {}
        for p, d in lst:
            side = SIDE_OF_OUTDIR[opposite(d) if inp else d]
            off = p[1] if side in 'EW' else p[0]
            sides.setdefault(side, []).append(off)
        return sides
    gi, go = grp(ins, True), grp(outs, False)
    sp = S.Spec([S.Group(s, len(v), positions=v) for s, v in gi.items()],
                [S.Group(s, len(v), positions=v) for s, v in go.items()], mix=mix)
    win = sp.window(W, H)
    if win is None:
        raise ValueError('ports do not fit')
    # finer flow units when the design's inner flows need them (splitter outputs get 1/k of a tile's flow;
    # outputs into the edge count too: use sinks-free flows only to get each tile's inflow)
    order = sorted(ins, key=lambda t: 0)
    u = needed_unit_mult(design, ins_in_lane_order(win, ins), win.D, win.ncom, [Fraction(sum(v), win.D) for v in lane_vecs(win)])
    if u > 1:
        sp = S.Spec(sp.inputs, sp.outputs, mix=mix, unit_mult=u)
        win = sp.window(W, H)
    return win, sp


def ins_in_lane_order(win, ins):
    """the inputs (tile, dir) ordered by which commodity their port carries"""
    def key(t):
        v = win.ports[(t[0], opposite(t[1]))][1]
        return max(range(len(v)), key=lambda i: v[i])
    return sorted(ins, key=key)


def lane_vecs(win):
    vs = [v for (p, d), (k, v) in win.ports.items() if k == 'in']
    return sorted(vs, key=lambda v: max(range(len(v)), key=lambda i: v[i]))


def pin(win, design):
    win.fixed = {(x, y): design.tiles.get((x, y)) for x in range(win.W) for y in range(win.H)}
    return win


def to_json(win, name=None):
    assert not win.port_options, 'free port positions not exported'
    js = dict(name=name or getattr(win, 'name', ''), W=win.W, H=win.H, D=win.D, ncom=win.ncom,
              ports=[[p[0], p[1], d, k, list(v)] for (p, d), (k, v) in sorted(win.ports.items())],
              fixed=[[p[0], p[1], c] for p, c in sorted(win.fixed.items())])
    if win.machines:
        assert not any(m.get('partial') for m in win.machines), 'partial machines are not exported'
        js['machines'] = [dict(bid=m['bid'], count=m['count'], need=list(m['need']), make=list(m['make']),
                               rots=m.get('rots')) for m in win.machines]
        js['closed_edges'] = bool(win.closed_edges)
    return js


def from_json(js):
    win = Window(js['W'], js['H'], js['ncom'], js['D'])
    for x, y, d, k, v in js['ports']:
        win.ports[((x, y), d)] = (k, list(v))
    win.fixed = {(x, y): c for x, y, c in js.get('fixed', [])}
    win.name = js.get('name', '')
    win.machines = [dict(m) for m in js.get('machines', [])]
    win.closed_edges = bool(js.get('closed_edges', False))
    return win


def save(win, path, name=None):
    with open(path, 'w') as f:
        json.dump(to_json(win, name), f)


def grid_text(grid, W, H):
    return '\n'.join(''.join(grid.get((x, y)) or '..' for x in range(W)) for y in range(H))


def parse_grid(text):
    return Design.from_text(text).tiles


def fixed_ok(win, tiles, which=False):
    """Does every fixed tile hold its piece? null or '..': forced empty; 'X?': piece X in any direction. which: the
    first tile that does not (None if all do)."""
    for p, c in win.fixed.items():
        have = tiles.get(p)
        if not (have is None if c in (None, '..') else have and have[0] == c[0] if c[1] == '?' else have == c):
            return p if which else False
    return None if which else True


def exact_check(win, grid):
    """Independent exact check of a full grid against a pinned window, using design.flows (fractions), the same
    engine as bmsolver/check.py, generalised to arbitrary per-port target vectors. Returns (ok, reason)."""
    tiles = {p: c for p, c in grid.items() if c}
    for p in tiles:
        if not win.inside(p):
            return False, 'tile outside window %s' % (p,)
    if not fixed_ok(win, tiles):
        return False, 'fixed tile %s changed' % (fixed_ok(win, tiles, True),)
    if not tiles:
        return False, 'empty'
    d = Design(tiles)
    D = win.D
    # pieces that no input reaches carry nothing: the game ignores them (a solver without an objective may leave
    # such stray pieces). Drop them before the flow check, so a stray closed loop can't make flows() singular.
    reach, stack, nxt = set(), [p for (p, od), (k, v) in win.ports.items() if k == 'in' and p in tiles], {}
    for p, q, k in d.links():
        nxt.setdefault(p, []).append(q)
    while stack:
        p = stack.pop()
        if p in reach:
            continue
        reach.add(p)
        stack += nxt.get(p, [])
    stray = [p for p in tiles if p not in reach]
    if stray:
        tiles = {p: c for p, c in tiles.items() if p in reach}
        d = Design(tiles)
    from bmsolver.pieces import push_dirs, step
    srcs, sinks, want = {}, set(), {}
    for (p, od), (k, v) in win.ports.items():
        if k == 'in':
            c = tiles.get(p)
            from bmsolver.pieces import accepts
            if c is None or not accepts(c, opposite(od)):
                return False, 'input port %s not accepted' % (p,)
            srcs[p] = [a + Fraction(b, D) for a, b in zip(srcs.get(p, [0] * win.ncom), v)]
        elif k == 'out':
            c = tiles.get(p)                                  # a port drains only what its tile pushes across it
            if c is None or od not in push_dirs(c):          # (flows() gave any tile there a phantom drain)
                return False, 'output port %s not pushed' % ((p, od),)
            sinks.add((p, od))
            want[(p, od)] = [Fraction(b, D) for b in v]
    # pieces pushing out across an edge with no port (belts/exits/splitter fronts would spill, splitter sides
    # facing a portless edge are ignored by the game -> flows() only counts linked outputs + sinks)
    for p, c in tiles.items():
        for dd in push_dirs(c):
            q = step(p, dd)
            if not win.inside(q) and (p, dd) not in sinks and c[0] in 'BOT':
                return False, 'piece %s %s pushes out of window with no port' % (p, c)
    # an inside piece that could accept from outside where an input port isn't is fine (nothing outside)
    try:
        inflow, drained = flows(d, srcs, sinks)
    except ValueError:
        return False, 'loop with no exit'
    for s, w in want.items():
        got = drained.get(s, [Fraction(0)] * win.ncom)
        if list(got) != w:
            return False, 'port %s gets %s want %s' % (s, [str(g) for g in got], [str(x) for x in w])
    outs = {p: 0 for p in tiles}
    for p, q, k in d.links():
        outs[p] += 1
    sink_t = {p for p, _ in sinks}
    for p, v in inflow.items():
        if sum(v) > 1:
            return False, 'overfull %s' % (p,)
        if sum(v) > 0 and outs[p] == 0 and p not in sink_t:
            return False, 'stuck %s' % (p,)
        if sum(v) == 0:
            return False, 'idle piece %s' % (p,)
    return True, 'ok' if not stray else 'ok (%d stray pieces ignored)' % len(stray)


def reachable(win, tiles):
    """the tiles some input port reaches through links (the rest carry nothing: strays)"""
    d = Design(tiles)
    reach, stack, nxt = set(), [p for (p, od), (k, v) in win.ports.items() if k == 'in' and p in tiles], {}
    for p, q, k in d.links():
        nxt.setdefault(p, []).append(q)
    while stack:
        p = stack.pop()
        if p in reach:
            continue
        reach.add(p)
        stack += nxt.get(p, [])
    return {p: c for p, c in tiles.items() if p in reach}


def check_py(win, grid):
    """bmsolver/check.py itself, for balancer windows (equal shares): mix when ncom > 1. Stray pieces (no input
    reaches them) are dropped first, as in exact_check."""
    from bmsolver.check import check
    tiles = reachable(win, {p: c for p, c in grid.items() if c})
    ins = sorted([(p, opposite(d)) for (p, d), (k, v) in win.ports.items() if k == 'in'],
                 key=lambda t: max(range(win.ncom), key=lambda i: win.ports[(t[0], opposite(t[1]))][1][i]))
    outs = sorted([(p, d) for (p, d), (k, v) in win.ports.items() if k == 'out'], key=lambda t: (t[0][1], t[0][0]))
    rates = [Fraction(sum(win.ports[(p, opposite(d))][1]), win.D) for p, d in ins]
    r = check(Design(tiles), ins, outs, rates=rates, mix=win.ncom > 1)
    return r['ok'], r


def gsim_one(win, grid, minutes=20, tol=2):
    """Game-sim check of a belt layout (RESEARCH s18 sf1_gsim1), one item kind per run so the splitters' item-by-item
    alternation cannot skew the result: (1) each input fed alone at its full rate: every output gets that input's
    share, sum over c of in[c] * out[c] / (all inputs' c); inputs sharing a commodity with another input are skipped
    (the spec fixes only their sum); (2) every input fed at once: every output gets its full planned total (congestion).
    Within tol items/min. Returns (ok, reason)."""
    from bmsolver import gsim
    from bmsolver.pieces import step
    pu = 480 / win.D
    ins = [(key, v) for key, (k, v) in win.ports.items() if k == 'in']
    outs = [(key, v) for key, (k, v) in win.ports.items() if k == 'out']
    tot = [sum(v[c] for _, v in ins) for c in range(win.ncom)]

    def sim(feed):
        w = copy.copy(win)
        w.ports = {key: ('in', [feed.get(key, 0)] + [0] * (win.ncom - 1)) if s[0] == 'in' else s
                   for key, s in win.ports.items()}
        rep = gsim.run(w, grid, [], items=['Copper Ore'] * win.ncom, per_unit=pu, recipes=[], minutes=minutes)
        return {key: sum(rep['outputs'].get('%d,%d' % step(key[0], key[1], 2), {}).values()) for key, _ in outs}
    for kj, vj in ins:
        if any(vj[c] and vj[c] != tot[c] for c in range(win.ncom)):
            continue
        got = sim({kj: sum(vj)})
        for ko, vo in outs:
            want = pu * sum(vj[c] * vo[c] / tot[c] for c in range(win.ncom) if vj[c])
            if abs(got[ko] - want) > tol:
                return False, 'input %s alone: output %s gets %.1f/min, want %.1f' % (kj, ko, got[ko], want)
    got = sim({kj: sum(vj) for kj, vj in ins})
    for ko, vo in outs:
        if abs(got[ko] - pu * sum(vo)) > tol:
            return False, 'all fed: output %s gets %.1f/min, want %.1f' % (ko, got[ko], pu * sum(vo))
    return True, 'ok'


# ---- machines (RESEARCH 9, step 1: no arms, no partial machines) -------------------------------------------------
MACHINE_GEO = json.load(open(os.path.join(ROOT, 'bmsolver', 'machines.json')))


def machine_parts(win, placed):
    """placed: [(type index, (ax, ay), o)] -> [(type, tiles, inputs [(tile, side)], outputs [(tile, d)])], from
    machines.json (side: the edge items come in across; an input takes items moving opposite to it)"""
    out = []
    for ti, (ax, ay), o in placed:
        r = next(r for r in MACHINE_GEO[str(win.machines[ti]['bid'])]['rots'] if r['o'] == o)
        out.append((ti, [(ax + a, ay + b) for a, b in r['tiles']], [((ax + a, ay + b), d) for a, b, d in r['inputs']],
                    [((ax + a, ay + b), d) for a, b, d in r['outputs']]))
    return out


def machine_check(win, grid, placed):
    """Independent exact check of a layout with machines (belts, splitters, undergrounds; no arms). Each placed
    machine takes in exactly need and puts out exactly make (per commodity), every belt link into a machine carries
    one kind (pure feeds), a machine's output is taken by the piece in front of it (or an out port), output ports
    get their targets, nothing overfull, stuck or idle. Steady state with every sink drained, as design.flows.
    Uses only design.flows/links and machines.json. Returns (ok, reason)."""
    from bmsolver.pieces import push_dirs, accepts, step
    tiles = {p: c for p, c in grid.items() if c}
    nc, D = win.ncom, win.D
    if any(c[0] == 'A' for c in tiles.values()):
        return False, 'arms are not supported by this check'
    for p in tiles:
        if not win.inside(p):
            return False, 'tile outside window %s' % (p,)
    if not fixed_ok(win, tiles):
        return False, 'fixed tile %s changed' % (fixed_ok(win, tiles, True),)
    for ti, a, o in placed:                                   # rotations: allowed by the spec and in machines.json
        if not 0 <= ti < len(win.machines):
            return False, 'unknown machine type %d' % ti
        rots = win.machines[ti].get('rots')
        if rots is not None and o not in rots:
            return False, 'machine type %d rotation %d not allowed' % (ti, o)
        if not any(r['o'] == o for r in MACHINE_GEO[str(win.machines[ti]['bid'])]['rots']):
            return False, 'machine type %d has no rotation %d' % (ti, o)
    parts = machine_parts(win, placed)
    for ti, mt in enumerate(win.machines):
        if mt.get('partial'):
            return False, 'partial machines are not supported by this check'
        if sum(1 for q in parts if q[0] == ti) != mt['count']:
            return False, 'machine type %d: %d placed, want %d' % (ti, sum(1 for q in parts if q[0] == ti), mt['count'])
    mtile = {}
    for k, (ti, mts, ins, outs) in enumerate(parts):
        for t in mts:
            if not win.inside(t) or t in tiles or t in mtile or t in win.fixed:      # bmown: no machine on a fixed tile
                return False, 'machine %d tile %s not free' % (k, t)
            mtile[t] = k
    # pieces no input or machine output reaches carry nothing (strays, as in exact_check): dropped first
    d = Design(tiles)
    nxt = {}
    for p, q, k in d.links():
        nxt.setdefault(p, []).append(q)
    stack = [p for (p, od), (kind, v) in win.ports.items() if kind == 'in' and p in tiles]
    stack += [step(t, od) for ti, mts, ins, outs in parts for t, od in outs if step(t, od) in tiles]
    reach = set()
    while stack:
        p = stack.pop()
        if p not in reach:
            reach.add(p)
            stack += nxt.get(p, [])
    if len(reach) < len(tiles):
        tiles = {p: c for p, c in tiles.items() if p in reach}
        d = Design(tiles)
    srcs, sinks, want = {}, set(), {}
    direct_in = {k: [Fraction(0)] * nc for k in range(len(parts))}     # input ports straight into a machine
    direct_out = {}                                                       # out port fed by a machine output
    acc_side = {}                                                         # (machine tile, moving dir) -> machine
    for k, (ti, mts, ins, outs) in enumerate(parts):
        for t, side in ins:
            acc_side[(t, opposite(side))] = k
    for (p, od), (kind, v) in win.ports.items():
        vec = [Fraction(b, D) for b in v]
        if kind == 'in':
            mv = opposite(od)
            if p in mtile:
                k = acc_side.get((p, mv))
                if k is None:
                    return False, 'input port %s not accepted by machine' % (p,)
                if sum(1 for x in vec if x) > 1:
                    return False, 'mixed feed from input port %s into machine %d' % (p, k)
                direct_in[k] = [a + b for a, b in zip(direct_in[k], vec)]
                continue
            c = tiles.get(p)
            if c is None or not accepts(c, mv):
                return False, 'input port %s not accepted' % (p,)
            srcs[p] = [a + b for a, b in zip(srcs.get(p, [Fraction(0)] * nc), vec)]
        else:
            want[(p, od)] = vec
            if p in mtile:
                continue                                                  # checked with the machine outputs
            c = tiles.get(p)
            if c is None or od not in push_dirs(c):
                return False, 'output port %s not pushed' % ((p, od),)
            sinks.add((p, od))
    # machine outputs: the piece in front takes the product (a source there), or a machine input there does (gamesim
    # links a machine output straight into a machine input), or an out port does
    direct_mm = []                                                        # (from machine, to machine)
    for k, (ti, mts, ins, outs) in enumerate(parts):
        make = [Fraction(b, D) for b in win.machines[ti]['make']]
        if len(outs) != 1:
            return False, 'machine %d: %d output tiles' % (k, len(outs))
        (t, od), = outs
        q = step(t, od)
        if (t, od) in win.ports:
            if win.ports[(t, od)][0] != 'out':
                return False, 'machine %d pushes into an input port' % k
            direct_out[(t, od)] = [a + b for a, b in zip(direct_out.get((t, od), [Fraction(0)] * nc), make)]
            continue
        if q in mtile and (q, od) in acc_side:
            direct_mm.append((k, acc_side[(q, od)]))
            continue
        c = tiles.get(q)
        if c is None or not accepts(c, od):
            if any(make):
                return False, 'machine %d output at %s not taken' % (k, t)
            continue
        srcs[q] = [a + b for a, b in zip(srcs.get(q, [Fraction(0)] * nc), make)]
    # belt links into machine inputs are sinks; a push into any other machine tile goes nowhere (stuck if loaded)
    feed = {}
    for p, c in tiles.items():
        for dd in push_dirs(c):
            q = step(p, dd)
            if q in mtile and (q, dd) in acc_side:
                sinks.add((p, dd))
                feed[(p, dd)] = acc_side[(q, dd)]
    for p, c in tiles.items():
        for dd in push_dirs(c):
            q = step(p, dd)
            if not win.inside(q) and (p, dd) not in sinks and c[0] in 'BOT':
                return False, 'piece %s %s pushes out of window with no port' % (p, c)
            if win.closed_edges and not win.inside(q) and (p, dd) not in win.ports and c[0] == 'S':
                return False, 'splitter %s %s faces a closed edge' % (p, c)
    if not srcs:
        inflow, drained = {}, {}
    else:
        try:
            inflow, drained = flows(d, srcs, sinks)
        except ValueError:
            return False, 'loop with no exit'
    got_in = {k: list(direct_in[k]) for k in range(len(parts))}
    for s_, k in feed.items():
        v = drained.get(s_, [Fraction(0)] * nc)
        if sum(1 for x in v if x) > 1:
            return False, 'mixed feed %s into machine %d' % (s_, k)
        got_in[k] = [a + b for a, b in zip(got_in[k], v)]
    for k, k2 in direct_mm:
        make = [Fraction(b, D) for b in win.machines[parts[k][0]]['make']]
        if sum(1 for x in make if x) > 1:
            return False, 'mixed feed from machine %d into machine %d' % (k, k2)
        got_in[k2] = [a + b for a, b in zip(got_in[k2], make)]
    for k, (ti, mts, ins, outs) in enumerate(parts):
        need = [Fraction(b, D) for b in win.machines[ti]['need']]
        if got_in[k] != need:
            return False, 'machine %d at %s gets %s want %s' % (k, mts[0], [str(x) for x in got_in[k]], [str(x) for x in need])
    for s_, w in want.items():
        g = direct_out.get(s_) if s_[0] in mtile else drained.get(s_, [Fraction(0)] * nc)
        if g is None or list(g) != w:
            return False, 'port %s gets %s want %s' % (s_, [str(x) for x in (g or [])], [str(x) for x in w])
    outs_n = {p: 0 for p in tiles}
    for p, q, k in d.links():
        outs_n[p] += 1
    sink_t = {p for p, _ in sinks}
    for p in tiles:
        v = inflow.get(p, [0] * nc)
        if sum(v) > 1:
            return False, 'overfull %s' % (p,)
        if sum(v) > 0 and outs_n[p] == 0 and p not in sink_t:
            return False, 'stuck %s' % (p,)
        if sum(v) == 0:
            return False, 'idle piece %s' % (p,)
    if direct_mm:                                                         # allowed (gamesim), not yet confirmed in game
        return True, 'ok (%d machine-to-machine links, unconfirmed in game)' % len(direct_mm)
    return True, 'ok'
