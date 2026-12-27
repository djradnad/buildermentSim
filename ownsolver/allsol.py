"""Every necessity-only balancer layout in one box (john 12-27): one bmown --all --storage --necessity search, which
prints each find and keeps it and its top/bottom mirror out of the rest of the search.

  python3 ownsolver/allsol.py N M W H [--timeout S] [--out FILE.jsonl] [--nostorage]
  python3 ownsolver/allsol.py export FILE.jsonl OUT.json NAME [NOTE]    a Map-page solve set (site/README.md)

The box has free port positions (inputs E, outputs W, side by side) as in run.py bal. Every find is re-checked
exactly; a find that is not necessity-only (the solver holds only local consequences of N2, N3 of RESEARCH 18.AH:
the normal form differs or a rule fails) is not kept. One layout per mirror pair is written to FILE as it comes;
a rerun blocks the layouts already there (and their mirrors) and goes on. Prints COMPLETE only when bmown answers
ALLDONE (port options exhausted, no uncertain leaf); otherwise INCOMPLETE (no claim). COMPLETE rests on the
--necessity nogoods being sound (each is a consequence of N2 or N3). ins / outs: [x, y, direction the items move].
Export notes a layout "open edge faces out" when a splitter's unlinked side faces out of the box (not a port)."""
import argparse
import copy
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..'), os.path.join(HERE, 'tests')]
from common import S, balancer_window, parse_grid, exact_check, grid_text  # noqa: E402
from run import win_json, BIN  # noqa: E402
from necform import normalize, nec_ok, links_of, open_sides  # noqa: E402
from bmsolver.pieces import step  # noqa: E402

FLIP = {'0': '2', '2': '0'}


def mirror(rows):
    return [''.join(r[i] + FLIP.get(r[i + 1], r[i + 1]) if r[i] != '.' else '..' for i in range(0, len(r), 2))
            for r in reversed(rows)]


def canon(rows):
    return min(tuple(rows), tuple(mirror(rows)))


def search(win0, blocked, timeout, extra):
    """bmown --all: yields (rows, window with the find's ports) for each find, then ('STATUS', status line)"""
    with tempfile.TemporaryDirectory() as d:
        sp, bp = os.path.join(d, 'w.json'), os.path.join(d, 'b.txt')
        json.dump(win_json(win0), open(sp, 'w'))
        open(bp, 'w').write('\n\n'.join('\n'.join(g) for g in blocked) + '\n')
        p = subprocess.Popen([BIN, sp, '--timeout', str(timeout), '--all', '--block', bp] + list(extra),
                             stdout=subprocess.PIPE, text=True)
        status = 'STATUS UNKNOWN (no answer)'
        for line in p.stdout:
            if line.startswith('SOLUTION'):
                rows = [next(p.stdout).strip() for _ in range(win0.H)]
                opts = [int(t) for t in next(p.stdout).split()[1:]]
                win = copy.deepcopy(win0)
                for grp, j in zip(win.port_options, opts):
                    win.ports.update(grp[j])
                win.port_options = []
                yield rows, win
            elif line.startswith('STATUS'):
                status = line.strip()
        p.wait()
        yield 'STATUS', status


def export(src, dst, name, note=''):
    sols = []
    for i, line in enumerate(open(src)):
        e = json.loads(line)
        g, W, H = parse_grid('\n'.join(e['grid'])), len(e['grid'][0]) // 2, len(e['grid'])
        win = balancer_window(len(e['ins']), len(e['outs']), W, H, [y for x, y, d in e['ins']], [y for x, y, d in e['outs']])
        assert exact_check(win, g)[0] and not nec_ok(g, win), e['grid']
        _, lk = links_of(g, win)
        out = any(not (0 <= q[0] < W and 0 <= q[1] < H) for p in g for q in [step(p, d) for d in open_sides(g, lk, p)])
        s = dict(name='%s #%d%s' % (name, i + 1, ' (%d storage)' % e['T'] if e['T'] else ''), grid=e['grid'], ins=e['ins'], outs=e['outs'])
        if out:
            s['note'] = 'open edge faces out'
        sols.append(s)
    json.dump(dict(name=name, note=note, solves=sols), open(dst, 'w'), indent=1)
    print('%s: %d solves, %d with an open edge facing out' % (dst, len(sols), sum('note' in s for s in sols)))


def main():
    if sys.argv[1] == 'export':
        return export(*sys.argv[2:])
    ap = argparse.ArgumentParser()
    ap.add_argument('n', type=int); ap.add_argument('m', type=int); ap.add_argument('W', type=int); ap.add_argument('H', type=int)
    ap.add_argument('--timeout', type=float, default=3600)
    ap.add_argument('--out', default=None)
    ap.add_argument('--nostorage', action='store_true')
    a = ap.parse_args()
    win0 = S.balancer(a.n, a.m).window(a.W, a.H)
    extra = ('--necessity',) + (() if a.nostorage else ('--storage',))
    out = a.out or 'all_%d%d_%dx%d.jsonl' % (a.n, a.m, a.W, a.H)
    kept = [json.loads(l) for l in open(out)] if os.path.exists(out) else []
    seen = {canon(e['grid']) for e in kept}
    blocked = [r for e in kept for r in (e['grid'], mirror(e['grid']))]
    print('resume: %d kept' % len(kept), flush=True)
    finds = rejected = 0
    for rows, win in search(win0, blocked, a.timeout, extra):
        if rows == 'STATUS':
            done = win.startswith('STATUS ALLDONE')
            print('%s %d:%d %dx%d: %d layouts (one per mirror pair); %d finds, %d not necessity-only (%s)'
                  % ('COMPLETE' if done else 'INCOMPLETE', a.n, a.m, a.W, a.H, len(kept), finds, rejected, win), flush=True)
            return 0 if done else 1
        finds += 1
        g = parse_grid('\n'.join(rows))
        ok = exact_check(win, g)
        if not ok[0]:
            print('CHECKFAIL', ok, '\n'.join(rows), flush=True)
            return 2
        if nec_ok(g, win) or normalize(g, win) != g:
            rejected += 1
            continue
        if canon(rows) in seen:
            continue
        seen.add(canon(rows))
        e = dict(grid=rows, ins=sorted([p[0], p[1], (d + 2) % 4] for (p, d), (k, v) in win.ports.items() if k == 'in'),
                 outs=sorted([p[0], p[1], d] for (p, d), (k, v) in win.ports.items() if k == 'out'),
                 pieces=len(g), T=sum(c[0] == 'T' for c in g.values()))
        kept.append(e)
        with open(out, 'a') as f:
            f.write(json.dumps(e) + '\n')
        print('LAYOUT %d (%d pieces, %d T)\n%s' % (len(kept), e['pieces'], e['T'], grid_text(g, a.W, a.H)), flush=True)


if __name__ == '__main__':
    sys.exit(main())
