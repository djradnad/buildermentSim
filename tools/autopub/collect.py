"""Unattended Map publishing (builder/autopub_design.md, signed with the auditor's changes 1-7): turn finished
every-layout runs into Map sets, with no commit and no push. Run by the site workflow's collect job on a schedule:

    python3 tools/autopub/collect.py SOURCES.json CACHE_DIR SITE_OUT

SOURCES.json (signed, site/auto/sources.json):
    {"repo": "owner/name", "parks": [sha, ...],
     "infeasible": [[n, W, H], ...],          boxes signed INFEASIBLE with storage (a layout at or under one is a
                                              contradiction); "old_nonstorage_claims" is a record only, never used
     "boxes": [{"n": 5, "W": 12, "H": 10, "prefix": "all55_12x10_", "args": "--all --storage --necessity",
                "name": "5:5 12x10, side-by-side ports", "what": "5:5 layouts in a 12x10 box with ..."}]}
A job's log is used only if it belongs to a listed park: its run's head_sha is in "parks", the checked-out commit in
the log is that sha, the logged bmown command is exactly ownsolver/bmown tools/longrun/specs/PREFIX+I_O.json
--timeout T ARGS, and the job concluded success. Each port option of allsol.options is ingested with allsol's own
ingest (which also checks that the SOLUTION blocks run 1..N for "STATUS ALLDONE N").
Label "Every solve found by one program (side-by-side ports only; ...)" only if every option ended ALLDONE with
UNCERTAIN 0, no log was cut (the 2 MB warning) and allsol says COMPLETE; else "Not a complete list", which names the
options that timed out and those not run yet. The n4 check must drop nothing. allsol pareto_families scores the list
with this checkout's bmsolver/score.py and exact_checks every layout it writes; every shown layout must also pass the
game simulator (common.gsim_one). Every grid is validated (cells .. or [BSIOT][0-3], size W x H, n inputs on the
east edge and n outputs on the west edge, on distinct rows). A box whose layouts sit at or under a box signed
INFEASIBLE with storage is a contradiction: ::error::, not published. A box that fails anything, has no layout,
or has a hand-signed set in SITE_OUT/solves is left out.
SITE_OUT is a copy of site/: new sets go to solves/auto_*.json, index.json gets their entries first ("section":
"auto", "at", newest first). Logs are cached by run and job id; a box whose completed job ids did not change reuses
its cached set; the cache key also holds the hashes of collect.py, score.py, allsol.py and common.py, so a code
change rebuilds every set. Exit 0 when SITE_OUT is complete and every file in solves/ parses; any error exits 1, and the
workflow then deploys site/ unchanged."""
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time

R = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), R]
import allsol  # noqa: E402

STRIP = re.compile(r'^\ufeff?(\d{4}-\d\d-\d\dT[\d:.]+Z )?')
CELL = re.compile(r'^(\.\.|[BSIOT][0-3])$')
SCORE = 'score v5'


def gh(path, raw=False, tries=3):
    """GET of the GitHub API with the job's own read-only token (gh reads GH_TOKEN)"""
    for k in range(tries):
        p = subprocess.run(['gh', 'api', path], capture_output=True, text=True)
        if raw and p.returncode and '--allow-escape-sequences' in p.stderr:     # newer gh refuses coloured job logs
            p = subprocess.run(['gh', 'api', path, '--allow-escape-sequences'], capture_output=True, text=True)
        if p.returncode == 0:
            return p.stdout if raw else json.loads(p.stdout)
        time.sleep(5 * (k + 1))
    raise RuntimeError('gh api %s: %s' % (path, p.stderr.strip()[:300]))


def runs_of(repo, sha):
    """the longrun runs of a park commit that planned its jobs (attempt 2 or later)"""
    rs = gh('repos/%s/actions/runs?head_sha=%s&per_page=20' % (repo, sha))['workflow_runs']
    return [r for r in rs if r['name'] == 'longrun' and r['run_attempt'] >= 2 and r['head_sha'] == sha]


def jobs_of(repo, rid):
    out, page = [], 1
    while True:
        js = gh('repos/%s/actions/runs/%d/jobs?filter=latest&per_page=50&page=%d' % (repo, rid, page))['jobs']
        out += js
        if len(js) < 50:
            return out
        page += 1


def job_key(name):
    m = re.match(r'run \(([^,]+),', name)
    return m.group(1) if m else None


def log(repo, rid, jid, cache):
    p = os.path.join(cache, 'logs', '%d_%d.txt' % (rid, jid))
    if not os.path.exists(p):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        t = gh('repos/%s/actions/jobs/%d/logs' % (repo, jid), raw=True)
        open(p + '.tmp', 'w').write('\n'.join(STRIP.sub('', line) for line in t.split('\n')))
        os.replace(p + '.tmp', p)
    return p


def bound(path, sha, spec, args):
    """None if the log is of this park and this spec with these args, else the reason"""
    L = open(path).read().split('\n')
    i = next((k for k, line in enumerate(L) if line.endswith('git log -1 --format=%H')), None)
    if i is None or i + 1 >= len(L) or L[i + 1].strip() != sha:
        return 'checked-out commit is not %s' % sha[:7]
    want = re.compile(r'^##\[group\]Run make -C ownsolver && ownsolver/bmown %s --timeout \d+ %s > out\.txt 2>&1 \|\| true$'
                      % (re.escape(spec), re.escape(args)))
    if not any(want.match(line) for line in L):
        return 'bmown command is not %s with %s' % (spec, args)
    return None


def cut(path):
    return any(line.startswith('##[warning]out.txt is') for line in open(path))


def uncertain0(path):
    """every TIME line of the log says UNCERTAIN 0"""
    t = [line for line in open(path) if line.startswith('TIME ')]
    return bool(t) and all(re.search(r'\bUNCERTAIN 0\b', line) for line in t)


def valid(e, n, W, H):
    g = e['grid']
    if len(g) != H or any(len(r) != 2 * W for r in g) or not all(CELL.match(r[x:x + 2]) for r in g for x in range(0, 2 * W, 2)):
        return False
    ins, outs = e['ins'], e['outs']
    if not (len(ins) == len(outs) == n) or len({y for _, y, _ in ins}) != n or len({y for _, y, _ in outs}) != n:
        return False
    return all(x == W - 1 and d == 1 for x, _, d in ins) and all(x == 0 and d == 1 for x, _, d in outs)


CODE = ('tools/autopub/collect.py', 'bmsolver/score.py', 'ownsolver/allsol.py', 'ownsolver/tests/common.py')


def code_hash():
    """sha256 of the code a set is built with: a change to any of it rebuilds every cached set"""
    h = hashlib.sha256()
    for f in CODE:
        h.update(open(os.path.join(R, f), 'rb').read())
    return h.hexdigest()


def box_set(b, done, cache, S):
    """the set of one box from its completed jobs {option: (run id, job id, log path, completed_at)}, or None"""
    n, W, H = b['n'], b['W'], b['H']
    labs = [o[0] for o in allsol.options(n, n, W, H)]
    key = hashlib.sha256(json.dumps([code_hash(), b, S.get('infeasible', []),
                                     sorted((k, v[1]) for k, v in done.items())]).encode()).hexdigest()[:16]
    base = 'auto_%d%d_%dx%d' % (n, n, W, H)
    kd = os.path.join(cache, 'sets', base)
    if os.path.exists(os.path.join(kd, key + '.json')):            # job list unchanged: reuse the cached set
        return json.load(open(os.path.join(kd, key + '.json')))
    d = os.path.join(cache, 'work', base)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    out = os.path.join(d, 'box.jsonl')
    timed, notrun, why, last = [], [], [], ''
    for lab in labs:
        if lab not in done:
            notrun.append(lab)
            continue
        _, _, p, _ = done[lab]
        r = subprocess.run([sys.executable, os.path.join(R, 'ownsolver', 'allsol.py'), str(n), str(n), str(W), str(H),
                            '--only', lab, '--ingest', p, '--out', out], capture_output=True, text=True)
        if r.returncode not in (0, 1):
            raise RuntimeError('ingest %s %s: %s' % (base, lab, r.stderr[-300:]))
        last = [x for x in r.stdout.strip().split('\n') if not x.startswith('EDGE')][-1]
        st = open(out[:-6] + '.status').read() if os.path.exists(out[:-6] + '.status') else ''
        if not re.search(r'^%s ALLDONE' % re.escape(lab), st, re.M):
            timed.append(lab)
        elif not uncertain0(p):
            timed.append(lab); why.append('%s: UNCERTAIN not 0' % lab)
        elif cut(p):
            timed.append(lab); why.append('%s: log cut at 2 MB' % lab)
    if not os.path.exists(out) or not open(out).read().strip():
        return None
    es = [json.loads(line) for line in open(out)]
    if not all(valid(e, n, W, H) for e in es):
        print('::warning::%s: a grid is not a valid %dx%d layout' % (base, W, H))
        return None
    hit = [f for f in S.get('infeasible', []) if f[0] == n and W <= f[1] and H <= f[2]]
    if hit:
        print('::error::%s: %d layouts at or under a box signed INFEASIBLE with storage (%s); not published, check by '
              'hand' % (base, len(es), hit))
        return None
    complete = not timed and not notrun and last.startswith('COMPLETE')
    r = subprocess.run([sys.executable, os.path.join(R, 'ownsolver', 'allsol.py'), 'n4', out, out + '.n4'],
                       capture_output=True, text=True)
    m = re.search(r'(\d+) with an unnecessary hop dropped, \d+ kept, (\d+) twins missing', r.stdout)
    if r.returncode != 0 or not m or m.group(1) != '0' or m.group(2) != '0':
        print('::warning::%s: n4 check failed: %s' % (base, r.stdout.strip()[-200:]))
        return None
    runs = ', '.join(sorted({str(v[0]) for v in done.values()}))
    search = 'search: bmown %s, necessity-only normal forms; %s' % (b['args'], SCORE)
    if complete:
        pre = 'Every solve found by one program (side-by-side ports only; %s): ' % search
    else:
        pre = 'Not a complete list (side-by-side ports only; %s; port options done %d of %d%s%s%s): ' % (
            search, len(labs) - len(timed) - len(notrun), len(labs),
            '; timed out: ' + ' '.join(timed) if timed else '', '; not run yet: ' + ' '.join(notrun) if notrun else '',
            '; ' + ', '.join(why) if why else '')
    pre += b['what'] + ' Collected automatically from run %s; not reviewed by hand.' % runs
    dst = os.path.join(d, base + '.json')
    r = subprocess.run([sys.executable, os.path.join(R, 'ownsolver', 'allsol.py'), 'pareto_families', out, dst,
                        b['name'] + ' (automatic)', pre], capture_output=True, text=True)
    if r.returncode != 0:                                            # solve_entry asserts exact_check on each layout
        print('::warning::%s: pareto failed: %s' % (base, r.stderr.strip()[-300:]))
        return None
    s = json.load(open(dst))
    from common import gsim_one
    for e in s['solves']:
        g, win = allsol.window_of(e)
        ok, reason = gsim_one(win, g)
        if not ok:
            print('::warning::%s: game simulator: %s' % (base, reason))
            return None
    files = {base + '.json': s}
    if s.get('beaten_file'):
        files[s['beaten_file']] = json.load(open(os.path.join(d, s['beaten_file'])))
    res = dict(files=files, entry=dict(name=b['name'] + ' (automatic)', file=base + '.json', section='auto',
                                        at=max(v[3] for v in done.values())), complete=complete)
    os.makedirs(kd, exist_ok=True)
    json.dump(res, open(os.path.join(kd, key + '.json'), 'w'))
    return res


def main(src, cache, site_out):
    S = json.load(open(src))
    repo = S['repo']
    have = {e['file'] for e in json.load(open(os.path.join(site_out, 'solves', 'index.json')))}
    jobs = {}                                # job name -> (run id, job id, completed_at, park sha); newest run wins
    for sha in S['parks']:
        for run in sorted(runs_of(repo, sha), key=lambda r: r['id']):
            for j in jobs_of(repo, run['id']):
                k = job_key(j['name'])
                if k and j['status'] == 'completed' and j['conclusion'] == 'success' and \
                        any(k.startswith(b['prefix']) for b in S['boxes']):
                    jobs[k] = (run['id'], j['id'], j['completed_at'], sha)
    sets = []
    for b in S['boxes']:
        if '%d%d_%dx%d.json' % (b['n'], b['n'], b['W'], b['H']) in have:   # the hand-signed set wins
            continue
        done = {}
        for lab, _ in allsol.options(b['n'], b['n'], b['W'], b['H']):
            k = b['prefix'] + lab.replace(',', '_')
            if k in jobs:
                rid, jid, at, sha = jobs[k]
                p = log(repo, rid, jid, cache)
                bad = bound(p, sha, 'tools/longrun/specs/%s.json' % k, b['args'])
                if bad:
                    print('::warning::%s: job %d left out: %s' % (k, jid, bad))
                    continue
                done[lab] = (rid, jid, p, at)
        if done:
            r = box_set(b, done, cache, S)
            if r:
                sets.append(r)
    sets.sort(key=lambda r: r['entry']['at'], reverse=True)        # newest first (ISO times sort as text)
    for r in sets:
        for f, s in r['files'].items():
            json.dump(s, open(os.path.join(site_out, 'solves', f), 'w'))
    ip = os.path.join(site_out, 'solves', 'index.json')
    idx = [r['entry'] for r in sets] + json.load(open(ip))
    json.dump(idx, open(ip, 'w'), indent=0)
    for f in os.listdir(os.path.join(site_out, 'solves')):          # every file must parse before it is deployed
        json.load(open(os.path.join(site_out, 'solves', f)))
    print('autopub: %d automatic sets (%s)' % (len(sets), ', '.join(r['entry']['file'] for r in sets)))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main(*sys.argv[1:4]))
    except Exception as ex:
        print('::error::autopub failed, the signed site is deployed instead: %s' % ex)
        sys.exit(1)
