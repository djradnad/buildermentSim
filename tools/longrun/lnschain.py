"""List the shrinks in finished band-LNS job logs and seed the next park from them (the LNS chain).
usage: python3 tools/longrun/lnschain.py JOBS_JSON_SHA LOG... [--park OUT.json]

JOBS_JSON_SHA: the commit whose tools/longrun/jobs.json ran the logs (job name -> spec, seed, args).
LOG: job logs, timestamps stripped (file name = job name + .txt).
Prints every shrink: job, size before -> after, seam, band, attempt time, elapsed time and the share of the job's
--budget used, then each job's best size and whether it ended mid-streak (a shrink in the last third of the budget).
--park: for every job that shrank, writes the shrunk spec and final grid to tools/longrun/specs/chain_<job>.{json,txt}
(spec = the job's spec with each recorded seam dropped by lns.smaller, grid = the job's final grid, exact_checked)
and a parked jobs.json at OUT.json with the same args (--cols in the east half shifted with the east edge), so the next park
continues from the new grid."""
import json, os, re, subprocess, sys
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path[:0] = [os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), R]
import lns
from common import from_json, parse_grid, exact_check, reachable, grid_text
from run import win_json

STEP = re.compile(r'^(\d+)x(\d+) drop (col|row) (\d+)\+(\d+) band (\d+): (ok|-) ([0-9.]+)s$')


def read_log(path):
    """(steps, best size, final grid rows, elapsed at the end)"""
    lines = [l.rstrip('\n') for l in open(path, errors='replace')]
    steps, t, best, grid = [], 0.0, None, []
    for i, l in enumerate(lines):
        m = STEP.match(l)
        if m:
            t += float(m.group(8))
            if m.group(7) == 'ok':
                steps.append(dict(W=int(m.group(1)), H=int(m.group(2)), axis=0 if m.group(3) == 'col' else 1,
                                  c=int(m.group(4)), k=int(m.group(5)), band=int(m.group(6)),
                                  dt=float(m.group(8)), t=t))
        m = re.match(r'^best (\d+)x(\d+) after (\d+)s$', l)
        if m:
            best, t = (int(m.group(1)), int(m.group(2))), float(m.group(3))
            grid = [r for r in lines[i + 1:i + 1 + best[1]]]
    return steps, best, grid, t


def main(argv):
    park = None
    if '--park' in argv:
        i = argv.index('--park'); park = argv[i + 1]; del argv[i:i + 2]
    sha, logs = argv[0], argv[1:]
    jobs = json.loads(subprocess.run(['git', '-C', R, 'show', '%s:tools/longrun/jobs.json' % sha],
                                     capture_output=True, text=True, check=True).stdout)
    jobs = {j['name']: j for j in (jobs['jobs'] if isinstance(jobs, dict) else jobs)}
    nxt = []
    for path in logs:
        name = os.path.basename(path)[:-4]
        if name not in jobs or jobs[name].get('solver') != 'lns':
            continue
        j = jobs[name]
        b = re.search(r'--budget (\d+)', j['args'])
        budget = float(b.group(1)) if b else None
        steps, best, grid, t = read_log(path)
        if best is None:
            print('%s: no "best" line (job cut or failed)' % name); continue
        for s in steps:
            print('SHRINK %s %dx%d -> %s %s %d band %d: attempt %.0fs, at %.0fs (%s of budget)'
                  % (name, s['W'], s['H'], '%dx%d' % ((s['W'] - s['k'], s['H']) if s['axis'] == 0 else (s['W'], s['H'] - s['k'])),
                     'col' if s['axis'] == 0 else 'row', s['c'], s['band'], s['dt'], s['t'],
                     '%.0f%%' % (100 * s['t'] / budget) if budget else '?'))
        streak = bool(steps) and budget and steps[-1]['t'] > budget * 2 / 3
        print('JOB %s best %dx%d, %d shrinks%s' % (name, best[0], best[1], len(steps), ', ended mid-streak' if streak else ''))
        if not (park and steps):
            continue
        spec, seed = j['spec'].split()[:2]
        win = from_json(json.load(open(os.path.join(R, spec))))
        for s in steps:
            win = lns.smaller(win, s['axis'], s['c'], s['k'])
        win.fixed = {}
        g = reachable(win, {p: v for p, v in parse_grid('\n'.join(grid)).items() if v})
        ok, why = exact_check(win, g)
        if (win.W, win.H) != best or not ok:
            print('%s: final grid fails (%dx%d, %s), not chained' % (name, win.W, win.H, why)); continue
        base = 'tools/longrun/specs/chain_%s' % name
        js = win_json(win); js['name'] = '%s %dx%d (chain of %s)' % (name, win.W, win.H, sha[:7])
        json.dump(js, open(os.path.join(R, base + '.json'), 'w'))
        open(os.path.join(R, base + '.txt'), 'w').write(grid_text(g, win.W, win.H) + '\n')
        args = j['args']
        m = re.search(r'--cols ([0-9,]+)', args)
        if m:                                       # seams keep their distance to the nearer edge
            ax = int(re.search(r'--axes (\d)', args).group(1)) if '--axes' in args else 0
            cols = [int(x) for x in m.group(1).split(',')]
            for s in steps:
                if s['axis'] == ax:
                    n0 = s['W'] if ax == 0 else s['H']
                    cols = [x - s['k'] if 2 * x >= n0 else x for x in cols]
            n = win.W if ax == 0 else win.H
            cols = sorted({x for x in cols if 1 <= x <= n - 2})
            if not cols:
                print('%s: no seam left in --cols, not chained' % name); continue
            args = args.replace(m.group(0), '--cols ' + ','.join(map(str, cols)))
        nxt.append(dict(j, name=re.sub(r'_c\d+$', '', name) + '_c%d' % (len(steps)), spec='%s.json %s.txt' % (base, base), args=args))
    if park and nxt:
        json.dump({'park': True, 'jobs': nxt}, open(park, 'w'), indent=1)
        print('park %s: %d jobs' % (park, len(nxt)))


if __name__ == '__main__':
    main(sys.argv[1:])
