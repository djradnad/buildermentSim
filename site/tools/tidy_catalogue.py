"""Apply the piece rules (necessity-only normal form N1-N4, ownsolver/necform.py) to every catalogue design.

    python3 site/tools/tidy_catalogue.py site/catalogue.json OUT.jsonl [--only ID,ID]

For each design: the normal form in the same box with the same ports. It replaces the design only when it is
balanced exactly with identical flows (exact_check, drained outputs), passes bmsolver/check.py and the game sim one
input at a time (gsim_one), beats or equals the design on the space score (bmsolver/score.py; when only
incomparable, the design stays), keeps the symmetry class (or a stricter one), and mixes items in game at least as
well (every input its own item, all fed at once: the largest gap between what an output gets of an item and its share,
items/min, may grow by at most TOL). One line per design: {id, changed, ok, reason, grid, pieces, gold, ...}.
"""
import json
import os
import sys

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [R, os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), os.path.dirname(os.path.abspath(__file__))]
from bmsolver.design import Design                                  # noqa: E402
from bmsolver import cleanup, gsim, score                           # noqa: E402
from bmsolver.pieces import step                                    # noqa: E402
from common import window_of_design, exact_check, check_py, gsim_one   # noqa: E402
from necform import normalize, nec_ok, drained                      # noqa: E402
from make_catalogue import symmetry, LOOSE                          # noqa: E402

TOL = 2
ITEMS = ["Atomic Locator", "Battery", "Carbon Fiber", "Coal", "Computer", "Concrete", "Condenser Lens", "Copper Ingot",
         "Copper Ore", "Copper Wire", "Coupler", "Earth Token", "Electric Motor", "Electromagnet", "Electron Microscope",
         "Empty Fuel Cell", "Energy Cube", "Enriched Uranium", "Gem Apple", "Gems", "Glass", "Gold", "Graphite",
         "Gyroscope", "Heat Sink", "Industrial Frame", "Iron Gear", "Iron Ingot", "Iron Ore", "Iron Plating",
         "Logic Circuit", "Magnetic Field Generator", "Matter Compressor", "Matter Duplicator", "Metal Frame",
         "Nano Wire", "Nuclear Fuel Cell", "Particle Glue", "Quantum Entangler", "Rotor", "Sand", "Silicon",
         "Stabilizer", "Steel", "Steel Rod", "Stone", "Super Computer", "Tank", "Tungsten Carbide", "Tungsten Ore",
         "Turbocharger", "Uranium Ore", "Wolframite", "Wood Frame", "Wood Log", "Wood Plank"]   # the game's items


def window(e):
    tiles = {(x, y): r[2 * x:2 * x + 2] for y, r in enumerate(e['grid']) for x in range(len(r) // 2) if r[2 * x] != '.'}
    ins = [((x, y), d) for x, y, d in e['ins']]
    outs = [((x, y), d) for x, y, d in e['outs']]
    win, _ = window_of_design(Design(tiles), ins, outs, mix=e['mixed'])
    return tiles, win


def mix_gap(win, g, minutes=20):
    """every input its own item, all fed at once: the largest |got - share| over outputs and items (items/min)"""
    pu = 480 / win.D
    rep = gsim.run(win, g, [], items=ITEMS[:win.ncom], per_unit=pu, recipes=[], minutes=minutes)
    tot = [sum(v[c] for (k, v) in win.ports.values() if k == 'in') for c in range(win.ncom)]
    gap = 0.0
    for (p, d), (k, v) in win.ports.items():
        if k != 'out':
            continue
        got = rep['outputs'].get('%d,%d' % step(p, d, 2), {})
        for c in range(win.ncom):
            share = pu * v[c] * sum(vv[c] for (kk, vv) in win.ports.values() if kk == 'in') / tot[c] if tot[c] else 0
            gap = max(gap, abs(got.get(ITEMS[c], 0) - share))
    return gap


def rows(g, W, H):
    return [''.join(g.get((x, y), '..') for x in range(W)) for y in range(H)]


def tidy(e):
    out = dict(id=e.get('id'), n=e['n'], m=e['m'], W=e['W'], H=e['H'], changed=False, ok=True)
    try:
        g, win = window(e)
    except Exception as ex:
        return dict(out, ok=False, reason='no window: %s' % ex)
    bad = nec_ok(g, win)
    out['rules'] = sorted({b[0].split(' ')[0] if b[0].startswith('unneeded') else b[0] for b in bad})
    h = normalize(g, win)
    if h == g:
        return out
    out['changed'] = True
    why = []
    if not exact_check(win, h)[0]:
        why.append('exact_check')
    if drained(g, win) != drained(h, win):
        why.append('flows differ')
    if not check_py(win, h)[0]:
        why.append('check_py')
    gs = gsim_one(win, h)
    if not gs[0]:
        why.append('gsim: ' + gs[1])
    if nec_ok(h, win):
        why.append('normal form breaks a rule')
    sp = lambda t: score.resources(dict(grid=rows(t, win.W, win.H), ins=e['ins'], outs=e['outs']))
    a, b = sp(h), sp(g)
    if not (a[:2] == b[:2] and a[2] <= b[2] or score.beats(a, b)):
        why.append('not as good on the space score')
    m0, m1 = symmetry(Design(g)), symmetry(Design(h))
    if LOOSE[m1] > LOOSE[m0]:
        why.append('symmetry %s -> %s' % (m0, m1))
    if win.ncom > 1 and not why:
        a, b = mix_gap(win, g), mix_gap(win, h)
        out['mix_gap'] = [round(a, 1), round(b, 1)]
        if b > a + TOL:
            why.append('mixes worse in game (%.1f -> %.1f)' % (a, b))
    if why:
        return dict(out, ok=False, reason='; '.join(why))
    dg, dh = Design(g), Design(h)
    return dict(out, grid=rows(h, win.W, win.H), pieces=[len(g), len(h)], gold=[cleanup.gold(dg), cleanup.gold(dh)],
                storage=[sum(c[0] == 'T' for c in g.values()), sum(c[0] == 'T' for c in h.values())],
                mode=[m0, m1])


def main(src, dst, only=None):
    es = json.load(open(src))['designs']
    done = set()
    if os.path.exists(dst):
        done = {(json.loads(l)['id'], json.loads(l)['n'], json.loads(l)['m']) for l in open(dst)}
    with open(dst, 'a') as f:
        for e in es:
            if (e.get('id'), e['n'], e['m']) in done or (only and e.get('id') not in only):
                continue
            r = tidy(e)
            f.write(json.dumps(r) + '\n')
            f.flush()
            print(r['id'], '%d:%d %dx%d' % (e['n'], e['m'], e['W'], e['H']), 'changed' if r['changed'] else '-',
                  'ok' if r['ok'] else 'KEPT: ' + r.get('reason', ''), r.get('pieces', ''), r.get('gold', ''), flush=True)


if __name__ == '__main__':
    a = sys.argv[1:]
    only = set(a[a.index('--only') + 1].split(',')) if '--only' in a else None
    main(a[0], a[1], only)
