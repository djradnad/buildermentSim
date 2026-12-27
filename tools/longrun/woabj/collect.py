"""Collect woabj job logs (RESEARCH 18.AE, spec s18/jobspec_woabj_w17.json 3720cc17) and apply its checks.
usage: python3 collect.py LOG...   (job logs, timestamps stripped; only the part before '== summary' is read)

Controls:  ctrl W18 405/512 passes only on EXIT 0, CANDIDATES with hits > 0 and woe_check's 'grids G exact_ok G
           mismatches 0' with G > 0 (CHECK_EXIT is no verdict). 8jyy9y is west-only: this control tests the e=0
           path only. ctrl east 2:2 6x3 parts 0..3/4: each the same, and together hits by e show e >= 1 hits.
W17 parts: k = 0..511 of --fshard k/512 at layer 6, each counted once. A part passes on EXIT 0, 'INF (open-stream
           join at line L, scope EMAX)', COVERAGE with 'fshard k/512 at layer 6' and '(all agreed)', the forward
           layers 1-6 = 6/62/531/4830/51440/594415, and the common BINDEX line. A k replaced by the re-split passes
           when all 8 parts k + 512 j of /4096 pass. Any missing, UNKNOWN, timed-out or failed part: W17 UNKNOWN.
           Hits in a W17 part: every grid gets exact_checked; one exact_ok grid reverses the claim.
No 17x3 claim follows from this script alone: the local W13 part 3 and all W14 parts must show exit 0 (auditor
addition 4) and checklist A-G applies."""
import re, sys
from collections import defaultdict

FL = [6, 62, 531, 4830, 51440, 594415]
W17_ARGS = re.compile(r'mitm 3 3 17 4 6 --mirror --batch 2000000 --fshard (\d+)/(512|4096) --fshardlayer 6 --time \d+ '
                      r'--recheck 1000 --maxhits 50')
W18_ARGS = 'mitm 3 3 18 4 6 --mirror --batch 2000000 --fshard 405/512 --fshardlayer 6 --time 18000 --recheck 1000 --maxhits 50'
EAST_ARGS = re.compile(r'mitm 2 3 6 3 6 --in 0,2 --out 0,2 --mirror --batch 100 --fshard [0-3]/4 --fshardlayer 1 '
                       r'--recheck 1000 --maxhits 1000')
BINDEX = 'backward members 1198713'
BX = ('Vv classes 917971', 'rows words 35166')


def parts(path):
    cur = None
    for line in open(path, errors='replace'):
        line = line.rstrip('\n')
        if line == '== summary':
            break
        if line.startswith('== PART '):
            cur = dict(args=line[8:], log=path, lines=[])
            yield cur
        elif cur is not None:
            cur['lines'].append(line)


def read(p):
    a = p['args'].split()
    p['N'], p['H'], p['W'] = int(a[1]), int(a[2]), int(a[3])
    m = re.search(r'--fshard (\d+)/(\d+)', p['args'])
    p['k'], p['K'] = (int(m.group(1)), int(m.group(2))) if m else (None, None)
    get = lambda pre: [x for x in p['lines'] if x.startswith(pre)]
    ex = get('EXIT ')
    p['exit'] = int(ex[-1].split()[1]) if ex else None
    p['result'] = (get('RESULT mitm') or [''])[-1]
    p['coverage'] = (get('COVERAGE') or [''])[-1]
    p['bindex'] = re.sub(r' t [0-9.]+$', '', (get('BINDEX') or [''])[-1])
    p['grids'] = (get('grids ') or [''])[-1]
    p['ijoin'] = (get('IJOIN') or [''])[-1]
    p['rss'] = (get('MAXRSS_MB') or ['MAXRSS_MB ?'])[-1].split()[1]
    p['wall'] = (get('WALL') or ['WALL ?'])[-1].split()[1]
    fl = {}
    for x in get('FLAYER f '):
        m = re.match(r'FLAYER f (\d+) col \d+ states (\d+)', x)
        if m:
            fl[int(m.group(1))] = int(m.group(2))
    p['fl_ok'] = [fl.get(i + 1) for i in range(6)] == FL
    return p


def grids_ok(p):
    m = re.match(r'grids (\d+) exact_ok (\d+) mismatches (\d+)', p['grids'])
    return bool(m) and int(m.group(1)) > 0 and m.group(1) == m.group(2) and m.group(3) == '0'


def hits(p):
    m = re.search(r'hits (\d+) ->', p['result'])
    return int(m.group(1)) if m else None


def control(p, need_fl, args, head):
    why = []
    if not (p['args'] == args if isinstance(args, str) else args.fullmatch(p['args'])): why.append('args differ from the spec')
    if head not in p['result']: why.append('RESULT header is not %r' % head)
    if p['exit'] != 0: why.append('EXIT %s' % p['exit'])
    if not (hits(p) and 'CANDIDATES' in p['result']): why.append('no CANDIDATES')
    if not grids_ok(p): why.append('grids line %r' % p['grids'])
    if need_fl and not p['fl_ok']: why.append('forward layers 1-6 differ')
    return why


def w17(p, bindex):
    why = []
    if not W17_ARGS.fullmatch(p['args']): why.append('args differ from the template')
    if 'N 3 H 3 W 17 L 4 EMAX 6:' not in p['result']: why.append('RESULT header is not N 3 H 3 W 17 L 4 EMAX 6')
    if p['exit'] != 0: why.append('EXIT %s' % p['exit'])
    if 'INF (open-stream join at line L, scope EMAX)' not in p['result']:
        why.append('RESULT %r' % p['result'][-90:])
    if 'fshard %d/%d at layer 6' % (p['k'], p['K']) not in p['coverage'] or '(all agreed)' not in p['coverage']:
        why.append('COVERAGE %r' % p['coverage'][-90:])
    if not p['fl_ok']: why.append('forward layers 1-6 differ')
    if p['bindex'] != bindex: why.append('BINDEX %r' % p['bindex'])
    return why


def main(logs):
    ps = [read(p) for p in [q for f in logs for q in parts(f)]]
    ok = True
    print('parts read %d from %d logs' % (len(ps), len(logs)))
    c18 = [p for p in ps if (p['N'], p['W'], p['k'], p['K']) == (3, 18, 405, 512)]
    for p in c18:
        why = control(p, True, W18_ARGS, 'N 3 H 3 W 18 L 4 EMAX 6:')
        print('CTRL W18 405/512 %s  rss %s MB wall %s s  %s | %s' % ('PASS' if not why else 'FAIL', p['rss'], p['wall'], p['grids'], '; '.join(why)))
    ce = [p for p in ps if (p['N'], p['W'], p['K']) == (2, 6, 4)]
    east, east_ok = 0, set()
    for p in sorted(ce, key=lambda p: p['k']):
        why = control(p, False, EAST_ARGS, 'N 2 H 3 W 6 L 3 EMAX 6:')
        if not why: east_ok.add(p['k'])
        m = re.search(r'hits by e ([0-9/]+)', p['ijoin'])
        e = [int(x) for x in m.group(1).split('/')] if m else []
        east += sum(e[1:])
        print('CTRL east 2:2 6x3 %d/4 %s  hits by e %s  %s | %s' % (p['k'], 'PASS' if not why else 'FAIL', '/'.join(map(str, e)), p['grids'], '; '.join(why)))
    east_pass = east > 0 and east_ok == {0, 1, 2, 3}
    print('CTRL east e>=1 hits %d, parts passed %d/4 (%s)' % (east, len(east_ok), 'PASS' if east_pass else 'FAIL'))
    w = [p for p in ps if (p['N'], p['H'], p['W']) == (3, 3, 17)]
    if not w:
        return
    bindexes = defaultdict(int)
    for p in w:
        bindexes[p['bindex']] += 1
    common = max(bindexes, key=bindexes.get)
    if not (BINDEX in common and all(b in common for b in BX)):
        print('BINDEX common line %r does not match the spec' % common); ok = False
    by = defaultdict(list)
    for p in w:
        if p['K'] not in (512, 4096):
            print('W17 part with fshard /%s: %s' % (p['K'], p['log'])); ok = False; continue
        by[(p['k'], p['K'])].append(p)
    rev = 0
    for (k, K), cp in sorted(by.items()):
        for p in cp:
            if hits(p):
                print('HITS W17 %d/%d in %s: %s %s' % (k, K, p['log'], p['result'], p['grids']))
                if re.match(r'grids \d+ exact_ok [1-9]', p['grids']): rev += 1
    passed, bad, missing, dup = 0, [], [], 0
    for k in range(512):
        cp = by.get((k, 512), [])
        dup += max(0, len(cp) - 1)
        if any(not w17(p, common) for p in cp):
            passed += 1; continue
        subs = [by.get((k + 512 * j, 4096), []) for j in range(8)]
        if all(any(not w17(p, common) for p in s) for s in subs):
            passed += 1; continue
        if not cp and not any(subs):
            missing.append(k)
        else:
            bad.append((k, '; '.join(w17(cp[-1], common)) if cp else 're-split incomplete'))
    for k, why in bad:
        print('W17 part %d: %s' % (k, why))
    rss = [int(p['rss']) for p in w if p['rss'].isdigit()]
    walls = [int(p['wall']) for p in w if p['wall'].isdigit()]
    print('W17 parts passed %d/512, failed %d, missing %d, duplicate logs %d, max rss %s MB, max wall %s s, sum wall %.1f h'
          % (passed, len(bad), len(missing), dup, max(rss, default='?'), max(walls, default='?'), sum(walls) / 3600))
    if missing:
        print('W17 missing parts: %s' % ' '.join(map(str, missing)))
    if rev:
        print('VERDICT W17: an exact_ok 17x3 3:3 grid was printed: the claim REVERSES (check the grids)')
    elif ok and passed == 512 and east_pass and any(not control(p, True, W18_ARGS, 'N 3 H 3 W 18 L 4 EMAX 6:') for p in c18):
        print('VERDICT W17: all 512 parts INF within scope (EMAX 6, east links, line 4); claim still gated by addition 4 and A-G')
    else:
        print('VERDICT W17: UNKNOWN')


if __name__ == '__main__':
    main(sys.argv[1:])
