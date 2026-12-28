"""18.AH Pareto enumeration: the layouts john's space score keeps (solver/own/score_pareto.py), searched directly.
Engine: bmp (gen_bmp/mk_bmp.py: bmown + --dom), with --storage --necessity as allsol.py uses.
Per port placement:
  1. find any layout outside the blocks (B sets of the layouts kept so far, and of their mirrors where the ports are
     top/bottom symmetric); normalize it (ownsolver/necform.normalize: N1-N4); check the lemma (the normal form's three
     sets are subsets of the find's);
  2. descent: re-solve with S = the current sets and B = the current sets (subset, and not all equal) until INFEASIBLE;
  3. ties: bmp --all with S = the minimal sets: every necessity-only layout with exactly those sets (minimality makes
     subset = equal; checked); keep the ones with the fewest corner splitters;
  4. block the minimal sets (B) and go to 1. INFEASIBLE in 1 = the front is complete for this placement.
Every kept layout passes exact_check and nec_ok and has no hop. UNKNOWN anywhere = the placement is INCOMPLETE.
  python3 -I pareto.py N W H IN_ROWS OUT_ROWS [--timeout S] [--out FILE.jsonl] [--bin BMP]   (rows like 0,1)"""
import sys, os, json, subprocess, tempfile, time, argparse
R = os.environ.get('BMROOT', '/home/claude/buildermentsim')
sys.path[:0] = [os.path.join(R, 'ownsolver'), os.path.join(R, 'ownsolver', 'tests'), R, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', 'solver', 'own')]
from common import balancer_window, parse_grid, exact_check
from run import win_json
from necform import normalize, nec_ok, hops
from score_pareto import res

FLIP = {'0': '2', '2': '0'}


def mirror(rows):
    return [''.join(r[i] + FLIP.get(r[i + 1], r[i + 1]) if r[i] != '.' else '..' for i in range(0, len(r), 2)) for r in reversed(rows)]


def rec(rows, win):
    return dict(grid=list(rows), ins=sorted([p[0], p[1], (d + 2) % 4] for (p, d), (k, v) in win.ports.items() if k == 'in'),
                outs=sorted([p[0], p[1], d] for (p, d), (k, v) in win.ports.items() if k == 'out'))


def rows_of(g, W, H):
    return [''.join(g.get((x, y), '..') or '..' for x in range(W)) for y in range(H)]


def dom_text(mode, sets, W, H):
    surf, under, spill = sets
    N = W * H
    def sk(q):
        x, y = q
        if 0 <= x < W and 0 <= y < H: return y * W + x
        if y < 0: p, e = (x, 0), 0
        elif x < 0: p, e = (0, y), 1
        elif y >= H: p, e = (x, H - 1), 2
        else: p, e = (W - 1, y), 3
        return N + 4 * (p[1] * W + p[0]) + e
    return '%s\nsurf %s\nunder %s\nspill %s\nend\n' % (mode, ' '.join(str(y * W + x) for x, y in sorted(surf)),
            ' '.join('%d:%d' % (p[1] * W + p[0], a) for p, a in sorted(under)), ' '.join(str(sk(q)) for q in sorted(spill)))


class Run:
    def __init__(s, win, a):
        s.win, s.a = win, a; s.W, s.H = win.W, win.H; s.calls = 0; s.t = 0.0; s.incomplete = False
        s.d = tempfile.mkdtemp(); s.sp = os.path.join(s.d, 'w.json'); json.dump(win_json(win), open(s.sp, 'w'))

    def bmp(s, dom, all_=False):
        dp = os.path.join(s.d, 'dom.txt'); open(dp, 'w').write(dom)
        t = time.time(); s.calls += 1
        args = [s.a.bin, s.sp, '--timeout', str(s.a.timeout), '--storage', '--necessity', '--dom', dp] + (['--all'] if all_ else [])
        out = subprocess.run(args, capture_output=True, text=True).stdout.splitlines()
        s.t += time.time() - t
        finds, status = [], 'UNKNOWN'
        for i, l in enumerate(out):
            if l.startswith('STATUS'):
                status = l.split()[1]
                if status == 'FOUND': finds.append(out[i + 1:i + 1 + s.H])
            if l.startswith('SOLUTION'): finds.append(out[i + 1:i + 1 + s.H])
        if status not in ('FOUND', 'INFEASIBLE', 'ALLDONE'): s.incomplete = True
        return status, finds

    def norm(s, rows):
        """normal form of a find, checked; and the lemma: its three sets are subsets of the find's"""
        g = parse_grid('\n'.join(rows)); assert exact_check(s.win, g)[0], rows
        g = {p: v for p, v in g.items() if v}
        h = normalize(g, s.win)
        while normalize(h, s.win) != h: h = normalize(h, s.win)
        assert exact_check(s.win, h)[0] and not nec_ok(h, s.win) and not hops(h)
        r0, r1 = res(rec(rows, s.win)), res(rec(rows_of(h, s.W, s.H), s.win))
        lemma = all(a <= b for a, b in zip(r1[1], r0[1])) and r1[2] <= r0[2]
        if not lemma: print('LEMMAFAIL', rows, flush=True)
        return rows_of(h, s.W, s.H), r1, lemma


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('N', type=int); ap.add_argument('W', type=int); ap.add_argument('H', type=int)
    ap.add_argument('ins'); ap.add_argument('outs')
    ap.add_argument('--timeout', type=float, default=600); ap.add_argument('--out', default='')
    ap.add_argument('--bin', default='/tmp/claude-0/-home-claude/56c6789d-f4d6-59a7-bbcc-10f0f1c9c4f7/scratchpad/T/b4/bmp')
    a = ap.parse_args()
    ins = [int(x) for x in a.ins.split(',')]; outs = [int(x) for x in a.outs.split(',')]
    win = balancer_window(a.N, a.N, a.W, a.H, ins, outs)
    S = Run(win, a); t0 = time.time()
    symmetric = sorted(a.H - 1 - y for y in ins) == sorted(ins) and sorted(a.H - 1 - y for y in outs) == sorted(outs)
    blocks, kept, nlemma, steps = [], [], 0, 0
    while True:
        st, f = S.bmp(''.join(blocks))
        if st != 'FOUND': break
        rows, r, lem = S.norm(f[0]); nlemma += not lem
        while True:                                                        # descent
            st2, f2 = S.bmp(''.join(blocks) + dom_text('S', r[1], a.W, a.H) + dom_text('B', r[1], a.W, a.H))
            if st2 != 'FOUND': break
            steps += 1
            rows2, r2, lem = S.norm(f2[0]); nlemma += not lem
            assert all(x <= y for x, y in zip(r2[1], r[1])) and r2[1] != r[1], 'descent did not shrink'
            rows, r = rows2, r2
        st3, f3 = S.bmp(dom_text('S', r[1], a.W, a.H), all_=True)           # ties
        ties = {}
        for t in f3:
            g = {p: v for p, v in parse_grid('\n'.join(t)).items() if v}
            if not exact_check(win, g)[0] or nec_ok(g, win) or normalize(g, win) != g or hops(g): continue
            rt = res(rec(t, win))
            assert rt[1] == r[1], 'tie with different sets: minimality broken'
            ties[min(tuple(t), tuple(mirror(t)))] = rt[2]
        if not ties: ties[min(tuple(rows), tuple(mirror(rows)))] = r[2]
        cmin = min(ties.values())
        for t, c in sorted(ties.items()):
            if c == cmin:
                kept.append(t)
                if a.out:
                    with open(a.out, 'a') as fo: fo.write(json.dumps(dict(rec(list(t), win), corner=c, ties=len(ties))) + '\n')
        print('KEPT %d (ties %d, min corner %d, descent steps so far %d) %.1fs' % (len(kept), len(ties), cmin, steps, time.time() - t0), flush=True)
        blocks.append(dom_text('B', r[1], a.W, a.H))
        if symmetric:
            m = res(rec(mirror(list(rows)), win))
            blocks.append(dom_text('B', m[1], a.W, a.H))
    print('PARETO N %d %dx%d in %s out %s: %s kept %d, bmp calls %d (%.1fs in bmp), lemma fails %d, total %.1fs' % (
        a.N, a.W, a.H, a.ins, a.outs, 'INCOMPLETE' if S.incomplete else 'COMPLETE', len(kept), S.calls, S.t, nlemma, time.time() - t0))


if __name__ == '__main__':
    main()
