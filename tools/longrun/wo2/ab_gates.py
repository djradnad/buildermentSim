"""18.AC gate suite for a frozen wo2 build.  Usage: python3 ab_gates.py WO2_BINARY [--big]
Runs every gate through ab_run.py (exact_check on every grid) and prints PASS/FAIL per gate and a final line
'GATES n PASS m FAIL k'.  --big adds 3:3 W=12 L=6 (about 3-9 min on 4 threads).
Expectations are pre-registered here:
  2:2 H=3 (in 1,2 out 0,1): W=4 INF for L=1..3; W=5 CANDIDATES with exact_ok>0 and mismatches 0 for L=1..4.
  negative control 2:2 W=4 L=2 --dropcap: mismatches > 0 (capacity sets are load-bearing).
  3:3 H=3 (signed INF for W<=15): INF for W=4..6, every L, with and without --mirror; W=7 L=3,4; W=9 L=4; W=10 L=4,5; W=11 L=5.
  flat join == plain join: identical orth-pass and member-test counts on 3:3 W=9 L=4 and W=11 L=5.
  fshard 0..2/3 and fshard 2/3 resplit 0..1/2 on 3:3 W=10 L=5: each 'no hit in this shard', ab_check PROVEN, and
     the shard COVERAGE counts (stored states, leaves, orth-pass) sum to the unsharded run's.
  --time 20 on 3:3 W=11 L=5 (2 threads): RESULT UNKNOWN, ab_check NOT PROVEN."""
import sys, os, re, subprocess, tempfile
HERE = os.path.dirname(os.path.abspath(__file__))
B = sys.argv[1]; BIG = '--big' in sys.argv
TMP = tempfile.mkdtemp(prefix='abg', dir=os.environ.get('ABG_TMP') or None)
res = []

def run(args, tag):
    fn = os.path.join(TMP, tag + '.log')
    with open(fn, 'w') as f:
        rc = subprocess.run([sys.executable, os.path.join(HERE, 'ab_run.py'), B] + args.split(), stdout=f, stderr=subprocess.STDOUT).returncode
    txt = open(fn).read()
    r = [l for l in txt.splitlines() if l.startswith('RESULT')]
    g = re.search(r'grids (\d+) exact_ok (\d+) mismatches (\d+)', txt)
    c = re.search(r'stored-forward-states (\d+) of (\d+) processed.*leaves (\d+), member tests (\d+), orth-pass (\d+)', txt)
    return dict(fn=fn, rc=rc, txt=txt, result=r[-1] if r else '', g=tuple(map(int, g.groups())) if g else None,
                cov=tuple(map(int, c.groups())) if c else None)

def gate(name, ok, info=''):
    res.append(ok); print('%s %s %s' % ('PASS' if ok else 'FAIL', name, info), flush=True)

def inf(o): return 'INF (west-only scope)' in o['result'] and o['g'] == (0, 0, 0)

IO = '--in 1,2 --out 0,1'
for L in (1, 2, 3):
    o = run('mitm 2 3 4 %d %s' % (L, IO), '22w4l%d' % L); gate('2:2 W4 L%d INF' % L, inf(o), o['result'])
for L in (1, 2, 3, 4):
    o = run('mitm 2 3 5 %d %s' % (L, IO), '22w5l%d' % L)
    gate('2:2 W5 L%d found exact' % L, o['g'] is not None and o['g'][1] > 0 and o['g'][2] == 0, str(o['g']))
o = run('mitm 2 3 4 2 %s --dropcap --maxhits 200' % IO, 'neg'); gate('negative control dropcap mismatches>0', o['g'] is not None and o['g'][2] > 0, str(o['g']))
for W in (4, 5, 6):
    for L in range(1, W):
        for m in ('', ' --mirror'):
            o = run('mitm 3 3 %d %d%s' % (W, L, m), '33w%dl%d%s' % (W, L, m.strip()))
            gate('3:3 W%d L%d%s INF' % (W, L, m), inf(o), o['result'])
for W, L in ((7, 3), (7, 4), (9, 4), (10, 4), (10, 5), (11, 5)):
    o = run('mitm 3 3 %d %d --mirror --threads 4' % (W, L), '33w%dl%d' % (W, L)); gate('3:3 W%d L%d INF' % (W, L), inf(o), o['result'])
    if (W, L) in ((9, 4), (11, 5)):
        p = run('mitm 3 3 %d %d --mirror --threads 4 --plainjoin' % (W, L), '33w%dl%dplain' % (W, L))
        gate('flat==plain W%d L%d' % (W, L), inf(p) and o['cov'] is not None and p['cov'] is not None and o['cov'][4] == p['cov'][4],
             'orth-pass %s vs %s' % (o['cov'] and o['cov'][4], p['cov'] and p['cov'][4]))
    if (W, L) == (10, 5): full = o
logs = []
for k in range(3):
    logs.append(run('mitm 3 3 10 5 --mirror --threads 4 --fshard %d/3' % k, 'fs%d' % k))
for j in range(2):
    logs.append(run('mitm 3 3 10 5 --mirror --threads 4 --fshard 2/3 --resplit %d/2' % j, 'rs%d' % j))
for o in logs: gate('shard ' + o['fn'].split('/')[-1], 'no hit in this shard' in o['result'] and o['g'] == (0, 0, 0), o['result'][-60:])
chk = lambda fs: subprocess.run([sys.executable, os.path.join(HERE, 'ab_check.py')] + [x['fn'] for x in fs], capture_output=True, text=True).stdout
for name, fs in (('K=3', logs[:3]), ('K=3 with residue 2 re-split', logs[:2] + logs[3:])):
    out = chk(fs); gate('ab_check %s PROVEN' % name, 'PROVEN (west' in out and 'NOT' not in out, out.strip().splitlines()[-1])
    s = [sum(x['cov'][i] for x in fs) for i in (1, 2, 4)]
    gate('shard sums == full %s' % name, s == [full['cov'][1], full['cov'][2], full['cov'][4]], '%s vs %s' % (s, [full['cov'][i] for i in (1, 2, 4)]))
out = chk(logs[:2]); gate('ab_check rejects missing residue', 'NOT PROVEN' in out)
o = run('mitm 3 3 11 5 --mirror --threads 2 --time 20', 'time20')
gate('--time gives UNKNOWN', 'UNKNOWN' in o['result'], o['result'][-70:])
out = chk([o]); gate('ab_check rejects UNKNOWN shard', 'NOT PROVEN' in out)
for bad in ('--fshard 3/3', '--fshard 0/0', '--resplit 2/2', '--shard -1/4'):
    o = run('mitm 3 3 5 3 --mirror ' + bad, 'range' + bad.replace(' ', '').replace('/', '_'))
    gate('refuses ' + bad, o['result'] == '' and 'ABORT' in o['txt'] and 'EXIT 3' in o['txt'])
    out = chk([o]); gate('ab_check rejects aborted run ' + bad, 'NOT PROVEN' in out)
o = run('mitm 3 3 4 3 --mirror --fshard 1/2', 'nostore'); gate('refuses fshard with no stored layer', o['result'] == '' and 'EXIT 3' in o['txt'])
tiny = [run('mitm 3 3 6 3 --mirror --fshard %d/64' % k, 'tiny%d' % k) for k in range(64)]
nempty = sum(1 for x in tiny if x['cov'] and x['cov'][1] == 0)
gate('empty shard parts print 0 of 0 (%d of 64 empty)' % nempty, nempty > 0 and all(x['cov'] and x['cov'][0] == x['cov'][1] for x in tiny))
out = chk(tiny); gate('ab_check PROVEN with empty parts', 'PROVEN (west' in out and 'NOT' not in out, out.strip().splitlines()[-1])
if BIG:
    o = run('mitm 3 3 12 6 --mirror --threads 4', '33w12l6'); gate('3:3 W12 L6 INF', inf(o), o['result'])
    print([l for l in o['txt'].splitlines() if l.startswith('COVERAGE')])
print('GATES %d PASS %d FAIL %d  (logs in %s)' % (len(res), sum(res), len(res) - sum(res), TMP))
