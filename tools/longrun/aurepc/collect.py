"""aurepc_collect.py SHA K LOG... : acceptance rules for a sharded aurepc run (auditor's independent W17 replication).

A run is INF (within scope: model of aurepj/aurepc, line L, EMAX) only if ALL of these hold; otherwise it is UNKNOWN:
  R1 every log has exactly one BUILD line and it names SHA (the frozen source);
  R2 every log has the same ARGS apart from the shard list, the same backward layer digests, the same BINDEX line and
     the same forward digests for layers 1..S (the shard layer);
  R3 for every shard k in 0..K-1 there is exactly one FSHARD k/K line and exactly one SHARDRESULT k/K line, in the same
     log, the FSHARD range is lo = n*k//K .. hi = n*(k+1)//K for one common n, and the SHARDRESULT says INF with hits 0;
  R4 every log ends with its RESULT line (shards m of m done -> INF), has no ABORT line, and its EXIT is 0
     (124 = timeout, 137 = killed / out of memory, 3 = overflow, anything else: UNKNOWN for the shards it held);
  R5 the sum of the per-shard joined counts is reported (no claim rests on it);
  R6 every ARGS line has the plain form 'ARGS N n H h W w L l EMAX e in  out  shards LIST/K layer S batch b ctrl - pin -/fb'
     (default in/out rows, so |in| = |out| = N; no negative-control flag; no pin), with 1 <= L < W, K > 1 and 1 <= S < W-L;
     every log carries L backward digests and S forward digests (layers 1..S); every printed layer size is < 2^32 - 1.
Only sharded runs (K > 1) can pass.
A shard that is missing, duplicated or in a failing log is listed; re-running it in a new job and adding that log is
allowed (the rules are checked over the whole set of logs).
Logs are raw job logs or out.txt; GitHub timestamps at line start are stripped."""
import re, sys

TS = re.compile(r'^\d{4}-\d\d-\d\dT[\d:.]+Z ')


def lines(fn):
    for l in open(fn, errors='replace'):
        yield TS.sub('', l.rstrip('\n'))


def main():
    sha, K, logs = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
    bad = []
    common = {}
    shard_fs, shard_res, joined = {}, {}, 0
    n_common = set()
    for fn in logs:
        L = list(lines(fn))
        build = [l for l in L if l.startswith('BUILD aurepc source sha256 ')]
        if len(build) != 1 or build[0].split()[-1] != sha:
            bad.append('%s: R1 BUILD %s' % (fn, build)); continue
        args = [l for l in L if l.startswith('ARGS ')]
        m6 = re.match(r'^ARGS N (\d+) H (\d+) W (\d+) L (\d+) EMAX (\d+) in  out  shards [0-9,-]+/(\d+) layer (\d+) batch \d+ ctrl - pin -/fb$', args[0]) if len(args) == 1 else None
        if not m6: bad.append('%s: R6 ARGS form %s' % (fn, args))
        else:
            N6, H6, W6, L6, E6, K6, S6 = map(int, m6.groups())
            if not (1 <= L6 < W6 and K6 == K and K > 1 and 1 <= S6 < W6 - L6): bad.append('%s: R6 ranges %s' % (fn, m6.groups()))
            nb = sum(1 for l in L if l.startswith('LAYER b ') and ' digest ' in l)
            nf = sum(1 for l in L if l.startswith('LAYER f ') and ' digest ' in l)
            if nb != L6 or nf != S6: bad.append('%s: R6 digest lines b %d (want %d) f %d (want %d)' % (fn, nb, L6, nf, S6))
        for l in L:
            m7 = re.match(r'^LAYER [bf] \d+ col \d+ .*?states (\d+)', l)
            if m7 and int(m7.group(1)) >= 2 ** 32 - 1: bad.append('%s: R6 layer size %s' % (fn, m7.group(1)))
        key = {
            'args': re.sub(r' shards \S+/', ' shards */', args[0]) if len(args) == 1 else None,
            'b': tuple(l for l in L if l.startswith('LAYER b ') and ' digest ' in l and True),
            'bindex': tuple(re.sub(r' t [\d.]+ rss \d+', '', l) for l in L if l.startswith('BINDEX ')),
            'fpre': tuple(re.sub(r' t [\d.]+ rss \d+', '', l) for l in L if l.startswith('LAYER f ') and ' digest ' in l),
        }
        key['b'] = tuple(re.sub(r' t [\d.]+ rss \d+', '', l) for l in key['b'])
        for k2, v in key.items():
            if k2 not in common: common[k2] = (v, fn)
            elif common[k2][0] != v: bad.append('%s: R2 %s differs from %s' % (fn, k2, common[k2][1]))
        if key['args'] is None: bad.append('%s: R2 ARGS lines %d' % (fn, len(args)))
        if any(l.startswith('ABORT') for l in L): bad.append('%s: R4 ABORT' % fn)
        ex = [l for l in L if re.match(r'^EXIT -?\d+', l)]
        if len(ex) != 1 or ex[0].split()[1] != '0': bad.append('%s: R4 EXIT %s' % (fn, ex))
        res = [l for l in L if l.startswith('RESULT aurepc ')]
        m = re.match(r'RESULT aurepc .* shards (\d+) of (\d+) done -> (\w+)', res[-1]) if len(res) == 1 else None
        if not m or m.group(1) != m.group(2) or m.group(3) != 'INF': bad.append('%s: R4 RESULT %s' % (fn, res))
        ok_log = not any(b.startswith(fn + ':') for b in bad)
        for l in L:
            m1 = re.match(r'FSHARD (\d+)/(\d+) layer \d+ states (\d+)\.\.(\d+) of (\d+) ', l)
            if m1:
                k, KK, lo, hi, n = map(int, m1.groups())
                if KK != K: bad.append('%s: R3 K %d' % (fn, KK)); continue
                n_common.add(n)
                if lo != n * k // K or hi != n * (k + 1) // K: bad.append('%s: R3 range of shard %d' % (fn, k))
                shard_fs.setdefault(k, []).append((fn, ok_log))
            m2 = re.match(r'SHARDRESULT (\d+)/(\d+) (\w+) joined (\d+) hits (\d+) ', l)
            if m2:
                k, KK, r, j, h = int(m2.group(1)), int(m2.group(2)), m2.group(3), int(m2.group(4)), int(m2.group(5))
                shard_res.setdefault(k, []).append((fn, ok_log, r, h))
                if ok_log and r == 'INF' and h == 0: joined += j
    if len(n_common) > 1: bad.append('R3 layer sizes differ: %s' % sorted(n_common))
    missing, dup, failed = [], [], []
    for k in range(K):
        fs = [x for x in shard_fs.get(k, []) if x[1]]
        rs = [x for x in shard_res.get(k, []) if x[1]]
        if not fs or not rs: missing.append(k); continue
        if len(fs) > 1 or len(rs) > 1: dup.append(k)
        if any(x[0] != rs[0][0] for x in fs) or rs[0][2] != 'INF' or rs[0][3] != 0: failed.append(k)
    print('COLLECT logs %d bad-lines %d shards %d missing %d duplicated %d not-INF %d joined %d'
          % (len(logs), len(bad), K, len(missing), len(dup), len(failed), joined))
    for b in bad[:50]: print('BAD', b)
    if missing: print('MISSING', ' '.join(map(str, missing[:200])))
    if dup: print('DUPLICATED', ' '.join(map(str, dup[:200])))
    if failed: print('NOT_INF', ' '.join(map(str, failed[:200])))
    verdict = 'INF' if not bad and not missing and not dup and not failed else 'UNKNOWN'
    print('VERDICT %s (scope: aurepc %s, line and EMAX as in ARGS)' % (verdict, sha[:8]))
    return 0 if verdict == 'INF' else 1


if __name__ == '__main__':
    sys.exit(main())
