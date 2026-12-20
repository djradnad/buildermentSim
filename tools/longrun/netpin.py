"""Network-pinned exact placement (bmsolver.netplace) of a catalogue layout's own network in its own box, with some of
its tiles pinned (RESEARCH 18.G1: routing with the splitter tiles fixed). FIND-only: an INFEASIBLE holds only for this
network, these pins and this box.
  netpin.py ID TIMEOUT [--pin splitters|all|none] [--workers K] [--engine cpsat|kissat]
The window is the layout's own (common.window_of_design: its ports and flow unit). Every find is checked with
netplace.check_layout and common.exact_check, and printed as rows."""
import json, os, sys, time
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import Design, window_of_design, reachable, exact_check
from bmsolver.netplace import extract, place, check_layout
argv = sys.argv[1:]
cid, tmo = argv[0], float(argv[1])
opt = lambda k, d: argv[argv.index(k) + 1] if k in argv else d
pin, workers, engine = opt('--pin', 'splitters'), int(opt('--workers', '4')), opt('--engine', 'cpsat')
c = next(c for c in json.load(open(os.path.join(ROOT, 'site', 'catalogue.json')))['designs'] if c['id'] == cid)
tiles = {(i // 2, y): l[i:i + 2] for y, l in enumerate(c['grid']) for i in range(0, len(l), 2) if l[i:i + 2] != '..'}
win, sp = window_of_design(Design(tiles), [((x, y), d) for x, y, d in c['ins']], [((x, y), d) for x, y, d in c['outs']], True)
tiles = reachable(win, tiles)
net = extract(tiles, win)
win.fixed = {'splitters': {p: v for p, v in tiles.items() if v[0] == 'S'}, 'all': dict(tiles), 'none': {}}[pin]
print('%s %dx%d network: edges %d splits %d merges %d; pinned %d tiles (%s)' % (cid, win.W, win.H, net['edges'],
      len(net['split']), len(net['merge']), len(win.fixed), pin), flush=True)
t0 = time.time()
r = place(net, win, timeout=tmo, workers=workers, engine=engine)
print('STATUS', r.get('status'), 'time %.1f' % (time.time() - t0), 'same_network', r.get('same_network'), flush=True)
if 'grid' in r:
    g = {p: v for p, v in r['grid'].items() if v}
    win.fixed = {}
    print('check_layout', check_layout(r['grid'], win, c['n']), 'exact_check', exact_check(win, g)[0],
          'same_as_record', g == tiles)
    print('\n'.join(''.join(g.get((x, y), '..') for x in range(win.W)) for y in range(win.H)))
