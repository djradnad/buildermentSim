"""RESEARCH 18.K: one Actions job = sf1 shrink local search (one seed, one deleted line), then near-miss repair (LNS):
for each near miss (score 1 first, then 2; at most --maxnm), for each radius r, fix every tile farther than r
(Chebyshev) from the near miss's bad tiles (overused tiles, start/goal tiles of failed nets) to its routed piece (or
empty), and run exact bmown FIND on the rest (--grow 1). Before the windows, each near miss also gets one exact bmown
FIND of the whole box with nothing pinned, seeded with --phaseseed from the near-miss grid (an overused tile seeded
with the first of its pieces). Every grid that comes back FOUND is re-checked here with common.exact_check and
common.gsim_one (each input alone, then all fed). No repair starts after --budget s (default 10500) from the job's
start. Nothing here is a proof: NOFIND/UNKNOWN is no claim.

  python3 sf1chain.py REPO NETS ID N W H INROWS OUTROWS FIXPLACE SQUEEZE SEED LSTIME
                      [--lsrounds 60] [--piecepen P] [--radii 2,3,4] [--rtime 300] [--maxnm 12] [--nmfile F]
                      [--budget 10500] [-- bmown args]
  (--nmfile F: skip the local search and repair the near misses in F, JSON lines or NEARMISS lines.)

Output lines (all to stdout, so they land in the job's out.txt):
  sf1 lines (LS ..., NEARMISS {json}, RESULT FOUND|NOFIND); then per repair
  REPAIR k score r free_tiles STATUS [exact_check ok|FAIL why] [gsim1 PASS|FAIL why] [grid rows joined by /]
  (r = seed: the seeded whole-box FIND, free_tiles = W*H)
  SUMMARY sf1 FOUND|NOFIND nearmiss M repairs R FOUND f"""
import json, os, subprocess, sys, tempfile, time
T0 = time.time()
here = os.path.dirname(os.path.abspath(__file__))
argv = sys.argv[1:]
extra = argv[argv.index('--') + 1:] if '--' in argv else []
argv = argv[:argv.index('--')] if '--' in argv else argv
def opt(name, default):
    return argv[argv.index(name) + 1] if name in argv else default
repo, nets, tid, n, W, H, inr, outr, fp, squeeze, seed, lstime = argv[:12]
n, W, H = int(n), int(W), int(H)
piecepen = opt('--piecepen', '0'); lsrounds = int(opt('--lsrounds', 60)); radii = [int(r) for r in opt('--radii', '2,3,4').split(',')]
rtime = int(opt('--rtime', 300)); maxnm = int(opt('--maxnm', 12)); nmfile = opt('--nmfile', None)
budget = float(opt('--budget', 10500))
sys.path[:0] = [repo, os.path.join(repo, 'ownsolver', 'tests')]
from common import balancer_window, to_json, from_json, parse_grid, exact_check, gsim_one
INR = [int(v) for v in inr.split(',')]; OUTR = [int(v) for v in outr.split(',')]

near, sf1_found = [], False
if nmfile:
    for line in open(nmfile):
        line = line.strip()
        if line.startswith('NEARMISS '): line = line[9:]
        if line.startswith('{'): near.append(json.loads(line))
else:
    cmd = [sys.executable, os.path.join(here, 'sf1.py'), repo, nets, tid, str(n), str(W), str(H), inr, outr,
           '--startplace', fp, '--lsearch', '100000000', '--lstime', lstime, '--lsrounds', str(lsrounds),
           '--seed', seed, '--workers', '1', '--piecepen', piecepen]
    if squeeze != '-': cmd += ['--squeeze', squeeze]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    after_end, sf1_rows = False, []
    for line in p.stdout:
        if line.startswith('LS end'): after_end = True
        elif after_end and line.startswith('    ') and len(sf1_rows) < H: sf1_rows.append(line.strip())
        print(line, end='', flush=True)                  # every LS line and every NEARMISS grid goes to out.txt
        if line.startswith('NEARMISS '): near.append(json.loads(line[9:]))
        if line.startswith('RESULT FOUND'): sf1_found = True
    p.wait()
    if sf1_found:                                        # sf1 found a full routing: re-check it the same way as repairs
        fullwin = balancer_window(n, n, W, H, INR, OUTR)
        ok, why = exact_check(fullwin, parse_grid('\n'.join(sf1_rows)))
        g1 = gsim_one(fullwin, {q: c for q, c in parse_grid('\n'.join(sf1_rows)).items() if c}) if ok else (False, 'not run')
        print('SF1CHECK exact_check', 'ok' if ok else 'FAIL_' + str(why).replace(' ', '_'),
              'gsim1', 'PASS' if g1[0] else 'FAIL_' + str(g1[1]).replace(' ', '_'), '/'.join(sf1_rows), flush=True)

def window_spec(nm, r):
    win = balancer_window(n, n, nm['W'], nm['H'], nm['inrows'], nm['outrows'])
    bad = [tuple(t) for t in nm['bad']]
    g = {(x, y): c for x, y, c in nm['grid']}
    fixed, free = {}, 0
    for x in range(nm['W']):
        for y in range(nm['H']):
            if any(max(abs(x - b[0]), abs(y - b[1])) <= r for b in bad): free += 1; continue
            c = g.get((x, y))
            if isinstance(c, list): return None, None, 0   # an overlap outside the window: cannot fix (not expected)
            fixed[(x, y)] = c
    win.fixed = fixed
    return win, to_json(win, name='nmrepair %s r%d' % (nm['id'], r)), free

def seed_spec(nm):
    """the whole box, nothing pinned, and the near-miss grid as a --phaseseed file (overused tile: its first piece)"""
    win = balancer_window(n, n, nm['W'], nm['H'], nm['inrows'], nm['outrows'])
    g = {(x, y): (c[0] if isinstance(c, list) else c) for x, y, c in nm['grid']}
    sf = tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False)
    sf.write('\n'.join(''.join(g.get((x, y)) or '..' for x in range(nm['W'])) for y in range(nm['H'])) + '\n'); sf.close()
    return win, to_json(win, name='nmseed %s' % nm['id']), nm['W'] * nm['H'], sf.name

near.sort(key=lambda d: d['score'])
reps = found = 0
for k, nm in enumerate(near[:maxnm]):
    for r in ['seed'] + radii:
        if time.time() - T0 + rtime > budget: print('REPAIR', k, nm['score'], r, '-', 'SKIP budget', flush=True); continue
        seedf = None
        if r == 'seed':
            win, js, free, seedf = seed_spec(nm)
            how = ['--phaseseed', seedf]
        else:
            win, js, free = window_spec(nm, r)
            how = ['--grow', '1']
        if js is None: print('REPAIR', k, nm['score'], r, '-', 'SKIP overlap outside window', flush=True); continue
        f = tempfile.NamedTemporaryFile('w', suffix='.json', delete=False); json.dump(js, f); f.close()
        out = tempfile.NamedTemporaryFile('w+', suffix='.out', delete=False)
        t0 = time.time()
        subprocess.run([os.path.join(repo, 'ownsolver', 'bmown'), f.name, '--timeout', str(rtime)] + how + extra,
                       stdout=out, stderr=subprocess.DEVNULL)
        out.seek(0); lines = out.read().splitlines(); os.unlink(f.name); os.unlink(out.name)
        if seedf: os.unlink(seedf)
        st = lines[0].split()[1] if lines and lines[0].startswith('STATUS') else '?'
        reps += 1
        msg = ['REPAIR', k, nm['score'], r, free, st, '%.1fs' % (time.time() - t0)]
        if st == 'FOUND':
            rows = lines[1:1 + nm['H']]
            fullwin = balancer_window(n, n, nm['W'], nm['H'], nm['inrows'], nm['outrows'])   # check without the pins too
            ok, why = exact_check(fullwin, parse_grid('\n'.join(rows)))
            msg += ['exact_check', 'ok' if ok else 'FAIL_' + str(why).replace(' ', '_')]
            if ok:
                g1 = gsim_one(fullwin, {p: c for p, c in parse_grid('\n'.join(rows)).items() if c})
                msg += ['gsim1', 'PASS' if g1[0] else 'FAIL_' + str(g1[1]).replace(' ', '_')]
                found += bool(g1[0])
            msg += ['/'.join(rows)]
        print(*msg, flush=True)
        if st == 'FOUND' and found: break
    if found: break
print('SUMMARY sf1', 'FOUND' if sf1_found else 'NOFIND', 'nearmiss', len(near), 'repairs', reps, 'FOUND', found, flush=True)
