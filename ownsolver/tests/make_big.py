"""Write the big-case set: N:N balancers (N = 4, 5, 6) at the sizes in BIG, to specs/big_*.json, and a pinned copy
of every known design used, its stray pieces (ones no input reaches) removed, to specs/pin_big_*.json, exact-checked.
A case with a known design takes that design's ports and flow unit, so the design solves the free spec; the others
take centred ports (top-aligned when H - N is odd, as in cases.py). 5:5 runs at D = 240 (the 28x5 design needs it).
Lists the free specs in big_set.txt. Sources: big/*.txt (E in, W out) and site/catalogue.json."""
import json
import os

from common import ROOT, Design, S, window_of_design, pin, save, exact_check, check_py, reachable

HERE = os.path.dirname(os.path.abspath(__file__))
SPECS = os.path.join(HERE, 'specs')
# (n, W, H, known design or None)
BIG = [(4, 9, 5, None), (4, 9, 6, 'cat:2n8fx8'), (4, 10, 5, None), (4, 11, 5, 'cat:j1mwax'), (4, 19, 4, 'big/bal_4_4_19x4.txt'),
       (5, 5, 7, None), (5, 6, 6, None), (5, 7, 6, None), (5, 8, 5, None), (5, 12, 10, 'cat:20rn7v'), (5, 28, 5, 'big/bal_5_5_28x5.txt'),
       (6, 7, 7, None), (6, 8, 7, None), (6, 9, 6, None), (6, 13, 10, 'cat:hb9q7b'), (6, 28, 6, 'big/bal_6_6_28x6.txt')]
UNIT = {5: 4}                       # unit multiplier on the default D (5:5: 60 -> 240)


def load(src):
    if src.startswith('cat:'):
        c = next(c for c in json.load(open(os.path.join(ROOT, 'site', 'catalogue.json')))['designs'] if c['id'] == src[4:])
        tiles = {(i // 2, y): line[i:i + 2] for y, line in enumerate(c['grid']) for i in range(0, len(line), 2) if line[i:i + 2] != '..'}
        return Design(tiles), [((x, y), d) for x, y, d in c['ins']], [((x, y), d) for x, y, d in c['outs']]
    from bmsolver.check import find_ports
    d = Design.load(os.path.join(HERE, src)).normalized()
    ins, outs = find_ports(d)
    return d, ins, outs


def main():
    names = []
    for n, W, H, src in BIG:
        tag = '%d_%d_%dx%d' % (n, n, W, H)
        if src:
            d, ins, outs = load(src)
            assert d.size == (W, H), (src, d.size)
            win, sp = window_of_design(d, ins, outs, True)
            u = max(UNIT.get(n, 1), win.D // S.Spec(sp.inputs, sp.outputs, mix=True).window(W, H).D)
            sp = S.Spec(sp.inputs, sp.outputs, mix=True, unit_mult=u)
            win = sp.window(W, H)
            d = Design(reachable(win, d.tiles))                       # drop stray pieces (no input reaches them)
            ok, why = exact_check(pin(win, d), d.tiles)
            assert ok and check_py(win, d.tiles)[0], (src, why)
            save(win, os.path.join(SPECS, 'pin_big_%s.json' % tag), name='pin big %d:%d %dx%d' % (n, n, W, H))
            win.fixed = {}
        else:
            a = (H - n) // 2
            rows = list(range(a, a + n))
            sp = S.Spec([S.Group('E', n, positions=rows)], [S.Group('W', n, positions=rows)], mix=True, unit_mult=UNIT.get(n, 1))
            win = sp.window(W, H)
        name = 'big_%s.json' % tag
        save(win, os.path.join(SPECS, name), name='big %d:%d %dx%d%s' % (n, n, W, H, ' (known)' if src else ''))
        names.append('specs/' + name)
        print('%-24s D=%-4d %s' % (name, win.D, src or 'no known design'))
    open(os.path.join(HERE, 'big_set.txt'), 'w').write('\n'.join(names) + '\n')


if __name__ == '__main__':
    main()
