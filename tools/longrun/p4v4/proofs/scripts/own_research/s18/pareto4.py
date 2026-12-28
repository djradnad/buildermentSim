"""18.AH direct search for john's score v4 (solver/own/score_v4.py b59432dd via the auditor's fixrun.py). Per port placement: bmp --rawdom --pareto
(each find blocks every layout whose RAW planes, score.real = (pieces, covered lanes, pieces | spill), are
supersets-or-equal of its own, and of its mirror's where the ports are symmetric). Candidates = normal forms of the
finds (lemma, checked: raw planes only shrink). The raw front always contains the v3 front (Score's own first
step, auditor checking), so bmsolver.score.Score on the candidates gives the v3 like-groups.
COMPLETE only if every bmp search ends ALLDONE.
  python3 -I pareto4.py N W H [--placements i,o;i,o] [--timeout S] [--out FILE.jsonl] [--cands FILE.jsonl]"""
import sys, os, json, time, argparse, subprocess
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pareto import Run, rec, balancer_window
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'v4'))
import fixrun                      # auditor's exact v4 run: raw prefilter per port rows, then the full rule across ports
V = fixrun.V                       # solver/own/score_v4.py (b59432dd)


def groups_v4(S):
    keep, cand, R, Mi = fixrun.run(S)
    norm = lambda A: min(tuple(tuple(sorted(p)) for p in a) for a in A)
    G = {}
    for i in keep: G.setdefault(norm((R[i][1], Mi[i][1])), []).append(i)
    key = lambda i: (V.gold(S[i]), len(V.cells(S[i])), V.off(S[i]), i)
    return keep, {k: sorted(g, key=key) for k, g in G.items()}


def run_option(a, ins, outs):
    win = balancer_window(a.N, a.N, a.W, a.H, ins, outs)
    S = Run(win, a); t = time.time()
    sym = sorted(a.H - 1 - y for y in ins) == sorted(ins) and sorted(a.H - 1 - y for y in outs) == sorted(outs)
    dp = os.path.join(S.d, 'dom.txt'); open(dp, 'w').write('')
    out = subprocess.run([a.bin, S.sp, '--timeout', str(a.timeout), '--storage', '--necessity', '--dom', dp, '--pareto', '--rawdom'] + (['--pmirror'] if sym else []),
                         capture_output=True, text=True).stdout.splitlines()
    finds = [out[i + 1:i + 1 + a.H] for i, l in enumerate(out) if l.startswith('SOLUTION')]
    st = next((l for l in out if l.startswith('STATUS')), 'STATUS UNKNOWN')
    cands, nlem = {}, 0
    for f in finds:
        rows, _, lem = S.norm(f); nlem += not lem
        r = rec(rows, win); r0 = rec(f, win)
        nlem += not all(x <= y for x, y in zip(fixrun.rawp(r)[1], fixrun.rawp(r0)[1]))
        cands[tuple(rows)] = r
    return dict(st=st, finds=len(finds), cands=cands, nlem=nlem, t=time.time() - t)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('N', type=int); ap.add_argument('W', type=int); ap.add_argument('H', type=int)
    ap.add_argument('--placements', default=''); ap.add_argument('--timeout', type=float, default=3600)
    ap.add_argument('--out', default=''); ap.add_argument('--cands', default='')
    ap.add_argument('--bin', default=os.environ.get('BMP_BIN', '/tmp/claude-0/-home-claude/56c6789d-f4d6-59a7-bbcc-10f0f1c9c4f7/scratchpad/T/b6/bmp'))
    a = ap.parse_args(); t0 = time.time()
    if a.placements: P = [tuple(map(int, x.split(','))) for x in a.placements.split(';')]
    else: P = [(i, o) for i in range(a.H - a.N + 1) for o in range(a.H - a.N + 1) if (i, o) <= (a.H - a.N - i, a.H - a.N - o)]
    allc, complete = [], True
    for i, o in P:
        R = run_option(a, list(range(i, i + a.N)), list(range(o, o + a.N)))
        complete &= R['st'].startswith('STATUS ALLDONE')
        allc += list(R['cands'].values())
        print('OPTION %d,%d: %s finds %d candidates %d lemma fails %d, %.1fs' % (i, o, R['st'], R['finds'], len(R['cands']), R['nlem'], R['t']), flush=True)
    keep, G = groups_v4(allc) if allc else ([], {})
    groups = sorted(G.values())
    if a.cands:
        with open(a.cands, 'w') as fo:
            for s in allc: fo.write(json.dumps(s) + '\n')
    if a.out:
        with open(a.out, 'w') as fo:
            for g in groups: fo.write(json.dumps(dict(allc[g[0]], gold=V.gold(allc[g[0]]), members=len(g))) + '\n')
    print('PARETO4 %d:%d %dx%d: %s candidates %d v3-kept %d shown %d (like-groups), total %.1fs' % (a.N, a.N, a.W, a.H, 'COMPLETE' if complete else 'INCOMPLETE', len(allc), len(keep), len(groups), time.time() - t0), flush=True)


if __name__ == '__main__':
    main()
