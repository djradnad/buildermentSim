"""Regression for the reason checkers (--checkreasons child, --witness).
REASONFAIL1 (ka 2:2 7x4, sample 395): the reason "tile 13 lacks {B1,B2,S1}, tile 7 lacks {B1,S0,S1} => channel (10, d1)
present" holds under bmown's straddle definition of a channel literal (lit_prop), but chk/rf1_ka_2_2_7x4_grid.txt (a
valid 2:2 balancer with no real crossing there) broke a checker that read the real I->O pairing instead.
  1. the --premises child for that reason must be INFEASIBLE (the grid has the straddle, so it is no counterexample);
  2. the grid itself, pinned, must be FOUND (bmown accepts it);
  3. a normal run with --witness on that grid must report no WITNESSFAIL.
usage: python tests/checkreasons_reg.py"""
import json, os, subprocess, tempfile
D = os.path.dirname(os.path.abspath(__file__)); BM = os.path.join(D, '..', 'bmown')
SPEC = os.path.join(D, 'specs', 'ka_2_2_7x4_in_0_1_out_0_1.json')
PREM, GRID = os.path.join(D, 'chk', 'rf1_ka_2_2_7x4_premises.txt'), os.path.join(D, 'chk', 'rf1_ka_2_2_7x4_grid.txt')


def run(spec, *args):
    out = subprocess.run([BM, spec, '--timeout', '60', *args], capture_output=True, text=True).stdout
    return out.split('STATUS ')[1].split()[0], out


bad = 0
st = run(SPEC, '--dfs', '--premises', PREM)[0]
bad += st != 'INFEASIBLE'; print('premises child', st, 'ok' if st == 'INFEASIBLE' else 'FAIL')
s = json.load(open(SPEC)); rows = open(GRID).read().split()
s['fixed'] = [[x, y, rows[y][2 * x:2 * x + 2]] for y in range(s['H']) for x in range(s['W'])]
with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
    json.dump(s, f)
for args in ((), ('--dfs',)):
    st = run(f.name, *args)[0]
    bad += st != 'FOUND'; print('pinned', *args, st, 'ok' if st == 'FOUND' else 'FAIL')
os.unlink(f.name)
st, out = run(SPEC, '--witness', GRID)
nf = out.count('WITNESSFAIL'); ok = nf == 0 and 'WITNESS learned' in out
bad += not ok; print('witness', st, 'fails', nf, 'ok' if ok else 'FAIL')
print('PASS' if not bad else 'FAIL %d' % bad)
