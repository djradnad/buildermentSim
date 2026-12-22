"""18.AC shard checker for wo2 mitm runs.  Usage: python3 ab_check.py LOG [LOG ...]
Each LOG is the full stdout of `ab_run.py <wo2> mitm N H W L ... --fshard k/K [--resplit j/J] [--shard s/S]` on ONE frozen build.
Prints PROVEN (box INF, west-only scope, real flows) only if ALL of:
  1. every log has exactly one RESULT, one COVERAGE and one 'grids' line (a killed shard has none -> NOT PROVEN, i.e. UNKNOWN);
  2. no RESULT says UNKNOWN or CANDIDATES, every RESULT has 'hits 0 ->', every grids line is 'grids 0 exact_ok 0 mismatches 0';
  3. every COVERAGE line has processed == total stored-forward-states;
  4. all logs share N H W L mirror stream, the same backward layer sizes, and identical forward LAYER digests on every
     layer that is built in full (all but the shard part), so all shards split the same last layer;
  5. the shard parameters partition that last layer: one K for fshard, each residue 0..K-1 present; within a residue one J
     (J=1 means not re-split) with each j in 0..J-1 present; within each (k, j) one stream count S with each s present once.
     Duplicates are rejected, so no part is counted twice and none is missing.
Anything else prints NOT PROVEN with the reasons; that box stays UNKNOWN, never INF."""
import sys, re
from collections import defaultdict

def parse(fn):
    L = open(fn).read().splitlines()
    res = [l for l in L if l.startswith('RESULT')]
    cov = [l for l in L if l.startswith('COVERAGE')]
    gr = [l for l in L if l.startswith('grids')]
    errs = []
    if len(res) != 1 or len(cov) != 1 or len(gr) != 1:
        return None, ['%s: needs exactly one RESULT/COVERAGE/grids line (killed or incomplete shard = UNKNOWN)' % fn]
    r = res[0]
    if 'UNKNOWN' in r or 'CANDIDATES' in r or not re.search(r': hits 0 ->', r):
        errs.append('%s: %s' % (fn, r))
    if not re.match(r'grids 0 exact_ok 0 mismatches 0$', gr[0]):
        errs.append('%s: %s' % (fn, gr[0]))
    m = re.search(r'stored-forward-states (\d+) of (\d+) processed', cov[0])
    if not m or m.group(1) != m.group(2):
        errs.append('%s: incomplete coverage: %s' % (fn, cov[0]))
    h = re.search(r'N (\d+) H (\d+) W (\d+) L (\d+) mirror (\d+) stream (\d+) shard (\d+)/(\d+) fshard (\d+)/(\d+) resplit (\d+)/(\d+):', r)
    if not h:
        return None, errs + ['%s: unparsable RESULT' % fn]
    g = list(map(int, h.groups()))
    strip = lambda l: re.sub(r' t [\d.]+( rss_mb -?\d+)?$', '', l)
    full = tuple(strip(l) for l in L if l.startswith('LAYER') and '(shard part)' not in l)
    bl = tuple(re.sub(r' t [\d.]+$', '', l.strip()) for l in L if l.startswith('  b col'))
    return dict(fn=fn, box=tuple(g[:6]), s=(g[6], g[7]), f=(g[8], g[9]), r=(g[10], g[11]), full=full, bl=bl), errs

def check(logs):
    info, bad = [], []
    for fn in logs:
        d, e = parse(fn)
        bad += e
        if d: info.append(d)
    if not info:
        return ['no parsable logs'], None
    if len({i['box'] for i in info}) != 1: bad.append('logs differ in N H W L mirror stream: %s' % sorted({i['box'] for i in info}))
    if len({i['full'] for i in info}) != 1: bad.append('full forward LAYER digests differ between shards')
    if not info[0]['full']: bad.append('no full LAYER lines found')
    if len({i['bl'] for i in info}) != 1: bad.append('backward layer sizes differ between shards')
    Ks = {i['f'][1] for i in info}
    if len(Ks) != 1:
        bad.append('fshard K differs: %s' % sorted(Ks)); return bad, info
    K = Ks.pop()
    byk = defaultdict(list)
    for i in info: byk[i['f'][0]].append(i)
    if set(byk) - set(range(K)): bad.append('fshard residues out of range: %s' % sorted(set(byk) - set(range(K))))
    for k in range(K):
        if k not in byk: bad.append('fshard residue %d/%d missing' % (k, K)); continue
        Js = {i['r'][1] for i in byk[k]}
        if len(Js) != 1: bad.append('residue %d: mixed resplit counts %s' % (k, sorted(Js))); continue
        J = Js.pop()
        byj = defaultdict(list)
        for i in byk[k]: byj[i['r'][0]].append(i)
        if set(byj) - set(range(J)): bad.append('residue %d: resplit index out of range' % k)
        for j in range(J):
            if j not in byj: bad.append('residue %d resplit %d/%d missing' % (k, j, J)); continue
            Ss = {i['s'][1] for i in byj[j]}
            if len(Ss) != 1: bad.append('residue %d/%d: mixed stream-shard counts' % (k, j)); continue
            S = Ss.pop()
            got = sorted(i['s'][0] for i in byj[j])
            if got != list(range(S)): bad.append('residue %d resplit %d: stream shards %s, need 0..%d once each' % (k, j, got, S - 1))
    return bad, info

if __name__ == '__main__':
    bad, info = check(sys.argv[1:])
    print('CHECKED %d logs' % len(sys.argv[1:]))
    if bad:
        print('NOT PROVEN (box stays UNKNOWN):')
        for b in bad: print('  ' + b)
        sys.exit(1)
    N, H, W, L, mir, st = info[0]['box']
    print('PROVEN (west-only scope, real flows): %d:%d %dx%d L=%d INF; %d shard logs, equal digests on %d full layers, partition complete'
          % (N, N, W, H, L, len(info), len(info[0]['full'])))
