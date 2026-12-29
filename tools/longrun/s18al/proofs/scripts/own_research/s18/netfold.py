"""18.AH co-design step 3: place a FIXED network (census form) in a box with the folded-merge model
(bmsolver.netplace.place_fold, CP-SAT; every merge order at once; no storage pieces in that model).
FIND-only: INFEASIBLE holds for this network in this box and port rows only, without storage.
  python3 -I netfold.py rec  FILE.json IDX  N W H a b TIMEOUT    network of solve IDX of a Map/catalogue json
  python3 -I netfold.py cen  CENSUS.txt i:j N W H a b TIMEOUT    census lines i..j-1
  python3 -I netfold.py list NETS.jsonl i:j N W H a b TIMEOUT    lines {"k": [...], "tgt": [...], ...}
Ports: inputs on the east edge rows a..a+N-1, outputs on the west edge rows b..b+N-1 (netplace ports are
interchangeable). Every find is re-checked with check_layout (exact balance) and common.exact_check."""
import sys, os, json, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
R = os.environ.get('BMROOT', '/home/claude/buildermentsim')
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check
from bmsolver.netplace import place_fold, check_layout


def to_kt(s, N, arcs):
    k = [sum(1 for a, b in arcs if a == ('S', j)) for j in range(s)]
    code = lambda v: v[1] if v[0] == 'S' else s + v[1]
    tgt = [code(b) for a, b in arcs if a == ('I',)]
    for j in range(s): tgt += sorted(code(b) for a, b in arcs if a == ('S', j))
    return k, tgt


def run(k, tgt, N, W, H, a, b, tmo, label):
    win = balancer_window(N, N, W, H, list(range(a, a + N)), list(range(b, b + N)))
    r = place_fold(k, tgt, N, N, win, timeout=tmo, workers=int(os.environ.get('WORKERS', '1')))
    st = {'INFEASIBLE': 'INFEASIBLE', 'OPTIMAL': 'FOUND', 'FEASIBLE': 'FOUND'}.get(r['status'], 'UNKNOWN')
    line = 'FOLD %s k %s t %s box %d:%dx%d:%d:%d %s time %.1f' % (label, ' '.join(map(str, k)), ' '.join(map(str, tgt)), N, W, H, a, b, st, r['time'])
    if 'grid' in r:
        g = {p: v for p, v in r['grid'].items() if v}
        win.fixed = {}
        ok = check_layout(r['grid'], win, N); ex = exact_check(win, g)[0]
        line += ' check_layout %s exact_check %s same_network %s' % (ok, ex, r.get('same_network'))
        if not (ok and ex): line = line.replace(' FOUND ', ' FOUND-UNCHECKED ')
        print(line, flush=True)
        print('\n'.join(''.join(g.get((x, y), '..') for x in range(W)) for y in range(H)), flush=True)
    else:
        print(line, flush=True)
    return st


if __name__ == '__main__':
    mode, src, sel = sys.argv[1:4]
    N, W, H, a, b = map(int, sys.argv[4:9]); tmo = float(sys.argv[9])
    jobs = []
    if mode == 'rec':
        from netdata import layout_net, reduce_net
        rec = json.load(open(src))['solves'][int(sel)]
        s0, m, arcs0 = layout_net(rec, N); s, arcs, _, _ = reduce_net(s0, arcs0)
        jobs.append((to_kt(s, N, arcs), '%s#%s' % (rec.get('id', ''), sel)))
    else:
        i, j = map(int, sel.split(':'))
        if mode == 'cen':
            L = [l for l in open(src) if l.startswith('k:')]
            for n_, l in enumerate(L[i:j], i):
                k = list(map(int, l.split('|')[0].split(':')[1].split())); t = list(map(int, l.split('|')[1].split(':')[1].split()))
                jobs.append(((k, t), 'cen%d' % n_))
        else:
            L = [json.loads(l) for l in open(src) if l.strip()]
            for n_, d in enumerate(L[i:j], i): jobs.append(((d['k'], d['tgt']), d.get('id', 'net%d' % n_)))
    t0 = time.time(); cnt = {}
    for (k, t), lab in jobs:
        st = run(k, t, N, W, H, a, b, tmo, lab); cnt[st] = cnt.get(st, 0) + 1
    print('SUMMARY %s %s box %d:%dx%d:%d:%d %s total %.1f s' % (mode, sel, N, W, H, a, b, cnt, time.time() - t0), flush=True)
