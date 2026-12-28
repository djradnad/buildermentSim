"""Every necessity-only balancer layout in one box (design rule): for each port option, one bmown --all --storage
--necessity search, which prints each find and keeps it and its top/bottom mirror out of the rest of the search.

  python3 ownsolver/allsol.py N M W H [--timeout S] [--out FILE.jsonl] [--nostorage] [--only I,O]
  python3 ownsolver/allsol.py N M W H --only I,O --spec SPEC.json      the pinned spec of one option (for Actions)
  python3 ownsolver/allsol.py N M W H --only I,O --ingest OUT.txt     read that option's saved bmown --all output
  python3 ownsolver/allsol.py export FILE.jsonl OUT.json NAME [NOTE]    a Map-page solve set (site/README.md)
  python3 ownsolver/allsol.py families FILE.jsonl OUT.json NAME [NOTE]  the same, one solve per family
  python3 ownsolver/allsol.py pareto FILE.jsonl OUT.json NAME [NOTE]    only the layouts the space score keeps
  python3 ownsolver/allsol.py pareto_families FILE.jsonl OUT.json NAME [NOTE]   the same, grouped by family
  python3 ownsolver/allsol.py n4 FILE.jsonl OUT.jsonl     drop the layouts with an unnecessary hop (necform N4)

Port options: inputs E and outputs W, side by side; option I,O has its first input on row I and its first output on
row O (0 at the top). Only one option of each top/bottom mirror pair is searched: the other one's layouts are the
mirror images. Every find is re-checked exactly; a find that is not necessity-only (the solver holds only local
consequences of N2, N3 of RESEARCH 18.AH: the normal form differs or a rule fails) is not kept. One layout per mirror
pair is written to FILE as it comes, and each option's result (ALLDONE or UNKNOWN) to FILE.status; a rerun skips
the options marked ALLDONE and blocks the layouts kept so far. Prints COMPLETE only when every option is ALLDONE
(bmown: search exhausted, no uncertain leaf); otherwise INCOMPLETE with the options not done (no claim for them).
COMPLETE rests on the --necessity nogoods being sound (each is a consequence of N2 or N3).
ins / outs: [x, y, direction the items move].
Export notes a layout "open edge faces out" when a splitter's unlinked side faces out of the box (not a port).
A FAMILY (research 18.AH, solveset.py): the same real splitters (tile and facing) and the same link graph with
flows between input ports, real splitters and output ports; belts, tunnels, storage and corner splitters may differ.
The families set shows the member with the fewest pieces, families ordered by that, and counts in the notes."""
import argparse
import copy
import json
from collections import Counter
from fractions import Fraction
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..'), os.path.join(HERE, 'tests')]
from common import S, balancer_window, parse_grid, exact_check, grid_text  # noqa: E402
from run import win_json, BIN  # noqa: E402
from necform import normalize, nec_ok, links_of, open_sides, sinks_of, hops  # noqa: E402
from bmsolver import score  # noqa: E402
from bmsolver.design import Design, flows  # noqa: E402
from bmsolver.pieces import step, push_dirs  # noqa: E402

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


def window_of(e, grid=None):
    """(tiles, pinned window) of a kept layout, or of its top/bottom mirror image when grid is given"""
    H, W = len(e['grid']), len(e['grid'][0]) // 2
    iy, oy = [y for _, y, _ in e['ins']], [y for _, y, _ in e['outs']]
    if grid is not None:
        iy, oy = sorted(H - 1 - y for y in iy), sorted(H - 1 - y for y in oy)
    return parse_grid('\n'.join(grid or e['grid'])), balancer_window(len(iy), len(oy), W, H, iy, oy)


def family_key(g, win):
    """the link graph of research 18.AH solveset.py: edges from input ports and real splitters, followed through
    one-way pieces to the next real splitter or output port, with the per-item flow on each"""
    d, (_, lk), S = Design(g), links_of(g, win), sinks_of(win)
    srcs = {}
    for (p, od), (k, v) in win.ports.items():
        if k == 'in':
            srcs[p] = [x + Fraction(b, win.D) for x, b in zip(srcs.get(p, [0] * win.ncom), v)]
    inflow, _ = flows(d, srcs, S)
    nxt = {p: [] for p in g}
    for p, q, k in d.links():
        nxt[p].append(q)
    for (p, od) in S:
        if p in g and od in push_dirs(g[p]):
            nxt[p].append(('out', p[1]))
    real = {p for p, c in g.items() if c[0] == 'S' and len(lk[p]) >= 2}

    def follow(q):
        seen = set()
        while True:
            if q[0] == 'out':
                return q
            if q in real:
                return ('S', q, g[q])
            if q in seen or len(nxt[q]) != 1:
                return ('?', q)
            seen.add(q)
            q = nxt[q][0]
    E = [(('in', p[1]), -1, follow(p), tuple(Fraction(b, win.D) for b in v)) for (p, od), (k, v) in win.ports.items() if k == 'in']
    for p in real:
        sh = tuple(x / len(lk[p]) for x in inflow[p])
        E += [(('S', p, g[p]), dd, ('out', p[1]) if (p, dd) in S else follow(step(p, dd)), sh) for dd in lk[p]]
    return repr(tuple(sorted(E, key=repr)))


def solve_entry(e, name):
    g, win = window_of(e)
    assert exact_check(win, g)[0] and not nec_ok(g, win), e['grid']
    _, lk = links_of(g, win)
    W, H = win.W, win.H
    out = any(not (0 <= q[0] < W and 0 <= q[1] < H) for p in g for q in [step(p, d) for d in open_sides(g, lk, p)])
    s = dict(name=name + (' (%d storage)' % e['T'] if e['T'] else ''), grid=e['grid'], ins=e['ins'], outs=e['outs'])
    if out:
        s['note'] = 'open edge faces out'
    return s


def export(src, dst, name, note=''):
    sols = [solve_entry(json.loads(line), '%s #%d' % (name, i + 1)) for i, line in enumerate(open(src))]
    json.dump(dict(name=name, note=note, solves=sols), open(dst, 'w'), indent=1)
    print('%s: %d solves, %d with an open edge facing out' % (dst, len(sols), sum('note' in s for s in sols)))


def families(src, dst, name, note=''):
    es = [json.loads(line) for line in open(src)]
    fam = {}
    for e in es:
        k = min(family_key(*window_of(e)), family_key(*window_of(e, mirror(e['grid']))))
        fam.setdefault(k, []).append(e)
    best = sorted(((min(v, key=lambda e: (e['pieces'], e['grid'])), len(v)) for v in fam.values()),
                  key=lambda t: (t[0]['pieces'], -t[1], t[0]['grid']))
    sols = []
    for i, (e, n) in enumerate(best):
        s = solve_entry(e, '%s, family %d' % (name, i + 1))
        s['note'] = 'family %d, %d variant%s' % (i + 1, n, 's' if n > 1 else '') + ('; ' + s['note'] if 'note' in s else '')
        sols.append(s)
    per = Counter(e['pieces'] for e in es)
    stats = '%d layouts in %d families; fewest pieces %d; layouts per piece count: %s; %d use a storage.' % (
        len(es), len(fam), min(per), ', '.join('%d: %d' % kv for kv in sorted(per.items())), sum(e['T'] > 0 for e in es))
    json.dump(dict(name=name, note=(note + ' ' if note else '') + stats, solves=sols), open(dst, 'w'), indent=1)
    print('%s: %s' % (dst, stats))


def options(n, m, W, H):
    """the port options up to the top/bottom mirror: (label, pinned window); label "i,o" = first input row, first
    output row (0 at the top). The mirror of option i,o is H-n-i,H-m-o: its layouts are the mirrors of these."""
    win0 = S.balancer(n, m).window(W, H)
    out = []
    for i in range(H - n + 1):
        for o in range(H - m + 1):
            if (i, o) > (H - n - i, H - m - o):
                continue
            win = copy.deepcopy(win0)
            for grp, j in zip(win.port_options, (i, o)):
                win.ports.update(grp[j])
            win.port_options = []
            out.append(('%d,%d' % (i, o), win))
    return out


def keep(rows, win, kept, seen, out):
    """check one find; append it to out (FILE.jsonl) when it is new and necessity-only. False if not necessity-only"""
    g = parse_grid('\n'.join(rows))
    ok = exact_check(win, g)
    if not ok[0]:
        sys.exit('CHECKFAIL %s\n%s' % (ok, '\n'.join(rows)))
    if nec_ok(g, win) or normalize(g, win) != g:
        return False
    if canon(rows) not in seen:
        seen.add(canon(rows))
        e = dict(grid=rows, ins=sorted([p[0], p[1], (d + 2) % 4] for (p, d), (k, v) in win.ports.items() if k == 'in'),
                 outs=sorted([p[0], p[1], d] for (p, d), (k, v) in win.ports.items() if k == 'out'),
                 pieces=len(g), T=sum(c[0] == 'T' for c in g.values()))
        kept.append(e)
        with open(out, 'a') as f:
            f.write(json.dumps(e) + '\n')
    return True


def pareto(src, dst, name, note='', by_family=False):
    """every layout that no other layout of the list beats on the space score (bmsolver/score.py), in list order,
    or grouped by family (families with the fewest pieces first)"""
    es = [json.loads(line) for line in open(src)]
    keep = score.kept(es)
    if by_family:
        fam = {}
        for i, e in enumerate(es):
            k = min(family_key(*window_of(e)), family_key(*window_of(e, mirror(e['grid']))))
            fam.setdefault(k, []).append(i)
        groups = [(sorted((es[i] for i in v if i in keep), key=lambda e: (e['pieces'], e['grid'])), len(v)) for v in fam.values()]
        groups = sorted((g for g in groups if g[0]), key=lambda g: (g[0][0]['pieces'], g[0][0]['grid']))
    else:
        groups = [([es[i] for i in keep], len(es))]
    sols = []
    for f, (ks, n) in enumerate(groups):
        for j, e in enumerate(ks):
            s = solve_entry(e, '%s, family %d #%d' % (name, f + 1, j + 1) if by_family else '#%d' % (j + 1))
            fn = 'family %d: %d of its %d layouts kept; ' % (f + 1, len(ks), n) if by_family else ''
            s['note'] = fn + 'empty %d, underground %d, spill %d' % score.planes(e) + ('; ' + s['note'] if 'note' in s else '')
            sols.append(s)
    stats = 'Shown: the layouts that no other layout here beats on space (a subset of its tiles, underground tiles and spill ' \
            'tiles, or the same with fewer corner splitters): %d of %d kept' % (len(keep), len(es))
    if by_family:
        stats += ', %d families with a kept layout, %d without' % (len(groups), len(fam) - len(groups))
    json.dump(dict(name=name, note=(note + ' ' if note else '') + stats + '.', solves=sols), open(dst, 'w'), indent=1)
    print('%s: %s' % (dst, stats))


def pareto_families(src, dst, name, note=''):
    pareto(src, dst, name, note, True)


def n4(src, dst):
    """a list saved before N4: keep the layouts with no unnecessary hop. Each dropped layout's hop-free twin (its
    normal form: same box, same ports, same flows) must be in the list, else the list was not complete: exit 1."""
    es = [json.loads(line) for line in open(src)]
    have = {canon(e['grid']) for e in es}
    kept, dropped, missing = [], 0, []
    for e in es:
        g, win = window_of(e)
        if not hops(g):
            kept.append(e)
            continue
        dropped += 1
        h = normalize(g, win)
        twin = [''.join(h.get((x, y), '..') for x in range(win.W)) for y in range(win.H)]
        if nec_ok(h, win) or canon(twin) not in have:
            missing.append(e['grid'])
    with open(dst, 'w') as f:
        f.writelines(json.dumps(e) + '\n' for e in kept)
    print('%s: %d layouts, %d with an unnecessary hop dropped, %d kept, %d twins missing' % (
        src, len(es), dropped, len(kept), len(missing)))
    for m in missing[:5]:
        print('MISSING TWIN of', ' / '.join(m))
    return 1 if missing else 0


def main():
    modes = dict(export=export, families=families, pareto=pareto, pareto_families=pareto_families, n4=n4)
    if sys.argv[1] in modes:
        return modes[sys.argv[1]](*sys.argv[2:])
    ap = argparse.ArgumentParser()
    ap.add_argument('n', type=int); ap.add_argument('m', type=int); ap.add_argument('W', type=int); ap.add_argument('H', type=int)
    ap.add_argument('--timeout', type=float, default=3600, help='per port option')
    ap.add_argument('--out', default=None)
    ap.add_argument('--nostorage', action='store_true')
    ap.add_argument('--only', default=None, help='one port option "i,o"')
    ap.add_argument('--spec', default=None, help='write the pinned spec of --only to this file and stop')
    ap.add_argument('--ingest', default=None, help='read bmown --all output of --only (e.g. from Actions) instead of running')
    a = ap.parse_args()
    extra = ('--necessity',) + (() if a.nostorage else ('--storage',))
    out = a.out or 'all_%d%d_%dx%d.jsonl' % (a.n, a.m, a.W, a.H)
    stf = out[:-6] + '.status' if out.endswith('.jsonl') else out + '.status'
    kept = [json.loads(l) for l in open(out)] if os.path.exists(out) else []
    seen = {canon(e['grid']) for e in kept}
    done = dict(l.split(' ', 1) for l in open(stf).read().splitlines()) if os.path.exists(stf) else {}
    opts = [o for o in options(a.n, a.m, a.W, a.H) if a.only in (None, o[0])]
    if a.spec:
        json.dump(win_json(opts[0][1]), open(a.spec, 'w'))
        return 0
    for lab, win in opts:
        if done.get(lab, '').startswith('ALLDONE'):
            continue
        blocked = [r for e in kept for r in (e['grid'], mirror(e['grid']))]
        n0, finds, rejected = len(kept), 0, 0
        src = ingest(a.ingest, win) if a.ingest else search(win, blocked, a.timeout, extra)
        for rows, w in src:
            if rows == 'STATUS':
                st = 'ALLDONE' if w.startswith('STATUS ALLDONE') else 'UNKNOWN'
                done[lab] = '%s %d new layouts, %d finds, %d not necessity-only' % (st, len(kept) - n0, finds, rejected)
                with open(stf, 'a') as f:
                    f.write('%s %s\n' % (lab, done[lab]))
                print('option %s: %s' % (lab, done[lab]), flush=True)
                break
            finds += 1
            rejected += not keep(rows, w, kept, seen, out)
    labs = [o[0] for o in options(a.n, a.m, a.W, a.H)]
    miss = [l for l in labs if not done.get(l, '').startswith('ALLDONE')]
    print('%s %d:%d %dx%d: %d layouts (one per mirror pair)%s' % ('INCOMPLETE' if miss else 'COMPLETE', a.n, a.m, a.W, a.H,
          len(kept), '; port options not done: ' + ' '.join(miss) if miss else ''), flush=True)
    return 1 if miss else 0


def ingest(path, win0):
    """the finds and the status of a saved bmown --all output on the pinned window win0: the job's out.txt artifact
    (a log works too: its timestamps, and the byte-order mark that starts each log part, are stripped). The status
    is ALLDONE only if the SOLUTION blocks run 1..k in order, each is H rows of 2W tile characters and an OPTIONS
    line, and the ALLDONE count is k; else UNKNOWN (a cut or damaged output)."""
    L = [re.sub(r'^\ufeff?\d{4}-\d\d-\d\dT[\d:.]+Z ', '', l.rstrip('\n')).strip() for l in open(path)]
    tile = re.compile(r'^(\.\.|[BSIOT][0-3]){%d}$' % win0.W)
    k, bad, status = 0, None, None
    i = 0
    while i < len(L):
        l = L[i]
        if l.startswith('SOLUTION'):
            rows = L[i + 1:i + 1 + win0.H]
            if l != 'SOLUTION %d' % (k + 1):
                bad = bad or 'block %s after %d' % (l, k)
            if len(rows) < win0.H or not all(tile.match(r) for r in rows) or not L[i + 1 + win0.H:i + 2 + win0.H] or \
                    not L[i + 1 + win0.H].startswith('OPTIONS'):
                bad = bad or 'block %d is damaged' % (k + 1)
                i += 1
                continue
            k = int(l.split()[1]) if l.split()[1].isdigit() else k + 1
            yield rows, win0
            i += win0.H + 2
            continue
        if l.startswith('STATUS') and status is None:
            status = l
        i += 1
    if status is None:
        bad = bad or 'no status line'
    elif status.startswith('STATUS ALLDONE') and status != 'STATUS ALLDONE %d' % k:
        bad = bad or '%s but %d blocks' % (status, k)
    yield 'STATUS', ('STATUS UNKNOWN (%s)' % bad) if bad else status


if __name__ == '__main__':
    sys.exit(main())
