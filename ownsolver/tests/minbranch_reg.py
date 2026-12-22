"""Regression for bmown --minbranch (RESEARCH 18.U). Fixed layouts: inert_8jyy9y counts 6 branching splitters (of 14 S
tiles), 8jyy9y 6. Exactly-K case (the forcing path): 2:3 7x4 at K = 4 and 4:2 7x5 at K = 5 must stay FOUND over five seeds, each grid
with exactly K branching splitters (counted here, not by bmown).
usage: python tests/minbranch_reg.py [--checkmin]"""
import json, os, subprocess, sys
D = os.path.dirname(os.path.abspath(__file__)); BM = os.path.join(D, '..', 'bmown'); SP = os.path.join(D, 'specs')
DX, DY = [0, -1, 0, 1], [-1, 0, 1, 0]


def run(spec, *args):
    out = subprocess.run([BM, os.path.join(SP, spec), '--timeout', '300', *args], capture_output=True, text=True).stdout
    return out.split('STATUS ')[1].split()[0], out


def branching(spec, out):
    s = json.load(open(os.path.join(SP, spec))); W, H = s['W'], s['H']
    lines = out.split('\n'); i = next(k for k, l in enumerate(lines) if l.startswith('STATUS FOUND'))
    g = {(x, y): lines[i + 1 + y][2 * x:2 * x + 2] for y in range(H) for x in range(W)}
    outp = {(p[0], p[1], p[2]) for p in s['ports'] if p[3] == 'out'}
    acc = lambda c, d: c != '..' and ((c[0] in 'SI' and int(c[1]) == d) or (c[0] == 'B' and int(c[1]) != (d + 2) % 4))
    nb = 0
    for (x, y), c in g.items():
        if c[0] != 'S': continue
        o = int(c[1])
        n = sum(acc(g[(x + DX[d], y + DY[d])], d) if (x + DX[d], y + DY[d]) in g else (x, y, d) in outp for d in (o, (o + 1) % 4, (o + 3) % 4))
        nb += n >= 2
    return nb


extra = ['--checkmin'] if '--checkmin' in sys.argv else []
bad = 0
for spec, k in (('fix_3_3_18x3_inert_8jyy9y.json', 6), ('fix_3_3_18x3_8jyy9y.json', 6)):
    a, b = run(spec, '--minbranch', str(k))[0], run(spec, '--minbranch', str(k + 1))[0]
    ok = a == 'FOUND' and b == 'INFEASIBLE'; bad += not ok
    print(spec, 'minbranch', k, a, k + 1, b, 'ok' if ok else 'FAIL')
for spec, k in (('ka_2_3_7x4_in_1_2_out_0_1_2.json', 4), ('ka_4_2_7x5_in_0_1_2_3_out_1_2.json', 5)):
    for sd in range(1, 6):
        st, out = run(spec, '--minbranch', str(k), '--seed', str(sd), '--vnoise', str(sd), *extra)
        nb = branching(spec, out) if st == 'FOUND' else -1
        ok = st == 'FOUND' and nb == k and (not extra or 'CHECKMIN checked' in out and ' fail 0 ' in out)
        bad += not ok
        print(spec, 'minbranch', k, 'seed', sd, st, 'branching', nb, 'ok' if ok else 'FAIL')
print('MINBRANCH_REG', 'PASS' if bad == 0 else 'FAIL %d' % bad)
