"""Network-pinned exact placement (bmsolver.netplace).
Catalogue mode: a catalogue layout's own network in its own box, with some of its tiles pinned (RESEARCH 18.G1:
routing with the splitter tiles fixed). FIND-only: an INFEASIBLE holds only for this network, these pins and this box.
  netpin.py ID TIMEOUT [--pin splitters|all|none] [--workers K] [--engine cpsat|kissat]
The window is the layout's own (common.window_of_design: its ports and flow unit).
List mode (RESEARCH 18.G2 (iii)): each network of a census/mergeorders.py file in turn, in an N:N box with inputs on
E rows a.., outputs on W rows b.. (netplace ports are interchangeable), each with at most PER s, all within TIMEOUT.
  netpin.py NETS.jsonl TIMEOUT --box N:W:H:a:b [--range i:j] [--per PER] [--workers K] [--engine cpsat|kissat]
One line per merge order: NET id STATUS time; then per census network (all its merge orders in the range):
NETWORK census-line "INFEASIBLE (listed merge orders only)" (every listed order INFEASIBLE) | FOUND | OPEN, and SUMMARY.
mergeorders.py lists merge trees of arity 2-3 only, while one underground exit can merge up to 7 entrances (audit MO1),
so such an INFEASIBLE does not cover every merge order: use --fold for that claim. It holds in that box only. Every find is checked with netplace.check_layout, common.exact_check and common.gsim_one,
and printed as rows.
Folded mode (RESEARCH 18.M (d)): each census network line ("k: arities | t: targets") of a file, one folded-merge solve
covering all its merge orders, in the same box.
  netpin.py CENSUS.txt TIMEOUT --fold --box N:W:H:a:b [--range i:j] [--per PER] [--workers K]
One line per network: FOLD census-line INFEASIBLE | OPEN | UNKNOWN time. INFEASIBLE rules that network out of this box
under every merge order. OPEN (the folded model has a layout) is no find: the layout is printed with check_layout,
same_network, exact_check and gsim1, and the network stays for per-order netpin. Then SUMMARY."""
import json, os, sys, time
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import Design, window_of_design, reachable, exact_check, balancer_window, gsim_one
from bmsolver.netplace import extract, place, check_layout, place_fold
argv = sys.argv[1:]
cid, tmo = argv[0], float(argv[1])
opt = lambda k, d: argv[argv.index(k) + 1] if k in argv else d
pin, workers, engine = opt('--pin', 'splitters'), int(opt('--workers', '4')), opt('--engine', 'cpsat')


def show(r, win, n):
    g = {p: v for p, v in r['grid'].items() if v}
    win.fixed = {}
    print('check_layout', check_layout(r['grid'], win, n), 'exact_check', exact_check(win, g)[0], 'gsim1',
          gsim_one(win, g)[0])
    print('\n'.join(''.join(g.get((x, y), '..') for x in range(win.W)) for y in range(win.H)), flush=True)
    return g


if '--fold' in argv:
    n, W, H, a, b = map(int, opt('--box', '').split(':'))
    nets = [l.strip() for l in open(cid) if l.strip().startswith('k:')]
    i, j = map(int, opt('--range', '0:%d' % len(nets)).split(':'))
    per, t_end, cnt = float(opt('--per', str(tmo))), time.time() + tmo, {}
    for line in nets[i:j]:
        left = t_end - time.time()
        k = list(map(int, line.split('|')[0].split(':')[1].split()))
        tgt = list(map(int, line.split('|')[1].split(':')[1].split()))
        if left < 1:
            st, r = 'NOTRUN', {}
        else:
            win = balancer_window(n, n, W, H, list(range(a, a + n)), list(range(b, b + n)))
            r = place_fold(k, tgt, n, n, win, timeout=min(per, left), workers=workers)
            st = {'INFEASIBLE': 'INFEASIBLE', 'OPTIMAL': 'OPEN', 'FEASIBLE': 'OPEN'}.get(r['status'], 'UNKNOWN')
        print('FOLD', line, st, 'time %.1f' % r.get('time', 0), flush=True)
        if 'grid' in r:
            print('same_network', r.get('same_network'))
            show(r, win, n)
        cnt[st] = cnt.get(st, 0) + 1
    print('SUMMARY fold nets %d:%d box %d:%d:%d:%d:%d' % (i, j, n, W, H, a, b), ' '.join('%s %d' % kv for kv in sorted(cnt.items())))
    sys.exit(0)
if cid.endswith('.jsonl'):
    n, W, H, a, b = map(int, opt('--box', '').split(':'))
    lines = [json.loads(l) for l in open(cid)]
    i, j = map(int, opt('--range', '0:%d' % len(lines)).split(':'))
    per, t_end, by = float(opt('--per', str(tmo))), time.time() + tmo, {}
    for L in lines[i:j]:
        left = t_end - time.time()
        if left < 1:
            st = 'NOTRUN'
        else:
            win = balancer_window(n, n, W, H, list(range(a, a + n)), list(range(b, b + n)))
            r = place(L['net'], win, timeout=min(per, left), workers=workers, engine=engine)
            st = r.get('status')
            print('NET', L['id'], st, 'time %.1f' % r.get('time', 0), flush=True)
            if 'grid' in r:
                show(r, win, n)
        by.setdefault(L['census'], []).append(st)
    for c, sts in by.items():
        v = 'FOUND' if any(x in ('FEASIBLE', 'OPTIMAL') for x in sts) else \
            'INFEASIBLE (listed merge orders only)' if all(x == 'INFEASIBLE' for x in sts) and len(sts) == next(L['orders'] for L in lines if L['census'] == c) else 'OPEN'
        print('NETWORK', c, v, 'orders', len(sts), ' '.join('%s:%d' % (x, sts.count(x)) for x in sorted(set(sts))))
    print('SUMMARY nets %d:%d box %d:%d:%d:%d:%d' % (i, j, n, W, H, a, b), ' '.join(
        '%s %d' % (x, sum(1 for s_ in by.values() for y in s_ if y == x)) for x in sorted({y for s_ in by.values() for y in s_})))
    sys.exit(0)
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
    print('same_as_record', show(r, win, int(c['n'])) == tiles)
