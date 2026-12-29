"""18.AL fair race (2x2: engine x network hint), one (engine, box) per call, seeds in turn, fixed cap, 1 core, no
storage, no necessity rules, the record's own port option for every engine.
  python3 -I race.py ENGINE CAT.json IDX N W H a b CAP SEEDS
ENGINE: cpsat_np   bmsolver.model.Model (no network), CP-SAT 1 worker, presolve/linearization/probing off
                   (as tools/longrun/cpsat.py)
        cpsat_def  same model, CP-SAT default parameters, 1 worker
        fold_np    bmsolver.netplace.build_fold with the record's own (reduced census) network, np parameters
        fold_def   same, default parameters (= netfold.py / the 8.7 s / 24.9 s ladder runs)
        bmown      ownsolver/bmown SPEC --timeout CAP --seed s
        bmown_ms   bmown --minsplit S, S = real splitters of the record's network: the only cheap sound network hint
                   bmown has (a layout of that network has >= S splitter tiles); it is NOT the full network
Every find is re-checked with common.exact_check; a find that fails it is printed FOUND-UNCHECKED and counts UNKNOWN.
Prints one RACE line per seed and a SUMMARY with the median time (UNKNOWN counted as CAP) and the UNKNOWN count."""
import sys, os, json, time, subprocess, statistics
HERE = os.path.dirname(os.path.abspath(__file__)); S18 = os.path.dirname(HERE)
ROOT = os.environ.get('BMROOT', os.path.abspath(os.path.join(S18, '..', '..', '..', '..')))
if not os.path.isdir(os.path.join(ROOT, 'bmsolver')): ROOT = '/home/claude/buildermentsim'
sys.path[:0] = [S18, ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import balancer_window, exact_check, to_json
from ortools.sat.python import cp_model
eng, cat, idx = sys.argv[1], sys.argv[2], int(sys.argv[3])
N, W, H, a, b = map(int, sys.argv[4:9]); cap = float(sys.argv[9]); seeds = [int(x) for x in sys.argv[10].split(',')]
win = balancer_window(N, N, W, H, list(range(a, a + N)), list(range(b, b + N)))
rec = json.load(open(cat))['solves'][idx]
from netdata import layout_net, reduce_net
from netfold import to_kt
s0, m, arcs0 = layout_net(rec, N); S, arcs, _, _ = reduce_net(s0, arcs0); k, tgt = to_kt(S, N, arcs)
def cp(seed, fold, np_):
    from bmsolver import model
    from bmsolver.netplace import build_fold
    t = time.time()
    mod = build_fold(k, tgt, N, N, win) if fold else model.Model(win)
    sv = cp_model.CpSolver(); p = sv.parameters
    p.max_time_in_seconds = cap - (time.time() - t); p.num_workers = 1; p.random_seed = seed
    if np_: p.cp_model_presolve, p.linearization_level, p.cp_model_probing_level = False, 0, 0
    st = sv.Solve(mod.m); el = time.time() - t
    if st in (cp_model.OPTIMAL, cp_model.FEASIBLE): return 'FOUND', el, {q: v for q, v in mod.grid(sv).items() if v}
    return ('INFEASIBLE' if st == cp_model.INFEASIBLE else 'UNKNOWN'), el, None
def bm(seed, ms):
    spec = os.path.join(os.environ.get('TMPDIR', '/tmp'), 'race_spec_%d_%d.json' % (os.getpid(), seed))
    json.dump(to_json(win), open(spec, 'w'))
    exe = os.environ.get('BMOWN', os.path.join(ROOT, 'ownsolver', 'bmown'))
    cmd = [exe, spec, '--timeout', str(int(cap)), '--seed', str(seed)] + (['--minsplit', str(S)] if ms else [])
    t = time.time()
    try: out = subprocess.run(cmd, capture_output=True, text=True, timeout=cap + 60).stdout
    except subprocess.TimeoutExpired: return 'UNKNOWN', time.time() - t, None
    el = time.time() - t; L = out.splitlines()
    if 'STATUS FOUND' in L:
        i = L.index('STATUS FOUND'); rows = L[i + 1:i + 1 + H]
        return 'FOUND', el, {(x, y): r[2 * x:2 * x + 2] for y, r in enumerate(rows) for x in range(W) if r[2 * x:2 * x + 2] != '..'}
    return ('INFEASIBLE' if 'STATUS INFEASIBLE' in out else 'UNKNOWN'), el, None
ts, unk = [], 0
for sd in seeds:
    if eng.startswith('cpsat') or eng.startswith('fold'): st, el, g = cp(sd, eng.startswith('fold'), eng.endswith('_np'))
    else: st, el, g = bm(sd, eng == 'bmown_ms')
    if st == 'FOUND' and not exact_check(win, g)[0]: st = 'FOUND-UNCHECKED'
    ok = st == 'FOUND' and el <= cap
    if not ok: unk += 1
    ts.append(el if ok else cap)
    print('RACE %s %s#%d %d:%dx%d:%d:%d S %d seed %d %s %.1f' % (eng, rec['id'], idx, N, W, H, a, b, S, sd, st, el), flush=True)
    if g and st == 'FOUND': print('\n'.join(''.join(g.get((x, y), '..') for x in range(W)) for y in range(H)), flush=True)
print('SUMMARY %s %s %d:%dx%d:%d:%d seeds %d median %.1f (UNKNOWN as cap %.0f) unknown %d' % (eng, rec['id'], N, W, H, a, b, len(seeds), statistics.median(ts), cap, unk), flush=True)
