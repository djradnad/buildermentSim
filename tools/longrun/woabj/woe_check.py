"""18.AC: exact_check every GRID printed by woe (east-link prototype). Usage: python3 -I woe_check.py N H W RAW [--in r,r --out r,r]
Prints 'grids G exact_ok K mismatches M east_link_grids E' (E = grids that contain a piece pushing or tunnelling east)."""
import sys, os
R = os.environ.get('BMROOT') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check
a = sys.argv[1:]
def opt(k, d):
    if k in a: i = a.index(k); v = a[i + 1]; del a[i:i + 2]; return [int(x) for x in v.split(',')]
    return d
N, H, W = int(a[0]), int(a[1]), int(a[2])
ins, outs = opt('--in', list(range(N))), opt('--out', list(range(N)))
win = balancer_window(N, N, W, H, ins, outs)
L = open(a[3]).read().splitlines(); i = 0; g_ = ok = bad = east = 0
while i < len(L):
    if not L[i].startswith('GRID'): i += 1; continue
    rows = L[i + 1:i + 1 + H]; i += H + 2; g_ += 1
    g = {(x, y): c for y, row in enumerate(rows) for x, c in enumerate(row.split()) if c != '..'}
    acc_e = lambda c: c is not None and ((c[0] == 'B' and c[1] != '1') or (c[0] in 'SI' and c[1] == '3'))
    pe = lambda c: c[1] == '3' if c[0] in 'BO' else (c[0] == 'S' and c[1] in '023')
    east += any(c[0] in 'IO' and c[1] == '3' or (pe(c) and acc_e(g.get((x + 1, y)))) for (x, y), c in g.items())
    r = exact_check(win, g)
    if r[0]: ok += 1
    else: bad += 1; print('MISMATCH', r, '\n' + '\n'.join(rows))
print('grids %d exact_ok %d mismatches %d east_link_grids %d' % (g_, ok, bad, east))
