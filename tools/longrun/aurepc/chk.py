"""chk.py GRIDS RAWLOG [--expect GRIDFILE]: exact_check every grid in an aurepc hits file (N, W, H, --in, --out are
read from the ARGS line of the aurepc output RAWLOG). Prints 'CHECK ... distinct D exact_ok K mismatches M' and, with
--expect, 'EXPECT found' or 'EXPECT missing' for that grid (rows of space-separated codes)."""
import os, re, sys
R = os.environ.get('BMROOT') or os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
sys.path[:0] = [R, R + '/ownsolver/tests']
from common import balancer_window, exact_check
a = sys.argv[1:]
fn, raw = a[0], a[1]
args = next(l for l in open(raw) if l.startswith('ARGS '))
m = re.match(r'ARGS N (\d+) H (\d+) W (\d+) L \d+ EMAX \d+ in (\S*) ?out (\S*) ?shards', args)
N, H, W = int(m.group(1)), int(m.group(2)), int(m.group(3))
ins = [int(v) for v in m.group(4).split(',')] if m.group(4) else list(range(N))
outs = [int(v) for v in m.group(5).split(',')] if m.group(5) else list(range(N))
win = balancer_window(N, len(outs), W, H, ins, outs)
grids = set()
for blk in open(fn).read().split('--'):
    rows = [r.split() for r in blk.strip().split('\n') if r.strip() and not r.startswith('box')]
    if rows: grids.add(tuple(tuple(r) for r in rows))
ok = 0
for g in grids:
    gg = {(x, y): c for y, row in enumerate(g) for x, c in enumerate(row) if c != '..'}
    r = exact_check(win, gg); ok += bool(r[0] if isinstance(r, tuple) else r)
print('CHECK %s N %d W %d H %d in %s out %s distinct %d exact_ok %d mismatches %d' % (fn, N, W, H, ins, outs, len(grids), ok, len(grids) - ok))
if '--expect' in a:
    e = tuple(tuple(l.split()) for l in open(a[a.index('--expect') + 1]) if l.strip())
    print('EXPECT %s' % ('found' if e in grids else 'missing'))
