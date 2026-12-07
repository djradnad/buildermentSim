"""bmown on the contiguous placements of one N:N box, in sequence: inputs on E in rows a..a+N-1, outputs on W in rows
b..b+N-1, mirror pairs (a, b) ~ (H-N-a, H-N-b) once (as questions/place.py).
  place.py n:W:H TIMEOUT [--shard i/S] [--classes a,b;a,b...] [-- bmown args]
--shard i/S keeps every S-th class from the i-th (0-based). One line per class: n W H a b STATUS TIME [grid rows]."""
import json, os, subprocess, sys, tempfile
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import balancer_window, to_json
argv = sys.argv[1:]
extra = argv[argv.index('--') + 1:] if '--' in argv else []
argv = argv[:argv.index('--')] if '--' in argv else argv
n, W, H = map(int, argv[0].split(':'))
timeout = argv[1]
shard, classes = (0, 1), None
for i, a in enumerate(argv):
    if a == '--shard':
        shard = tuple(map(int, argv[i + 1].split('/')))
    if a == '--classes':
        classes = [tuple(map(int, c.split(','))) for c in argv[i + 1].split(';')]
k = H - n
todo = classes or [(a, b) for a in range(k + 1) for b in range(k + 1) if (k - a, k - b) >= (a, b)]
todo = todo[shard[0]::shard[1]]
for a, b in todo:
    js = to_json(balancer_window(n, n, W, H, list(range(a, a + n)), list(range(b, b + n))))
    with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
        json.dump(js, f)
    o = subprocess.run([os.path.join(ROOT, 'ownsolver', 'bmown'), f.name, '--timeout', timeout] + extra,
                       capture_output=True, text=True).stdout
    os.unlink(f.name)
    lines = o.splitlines()
    st = next((l.split()[1] for l in lines if l.startswith('STATUS')), '?')
    stats = next((l for l in lines if l.startswith('TIME')), 'TIME ?')
    cdcl = next((l for l in lines if l.startswith('CDCL')), '')
    grid = '/'.join(lines[1:1 + H]) if st == 'FOUND' else ''
    print(n, W, H, a, b, st, stats.split()[1], grid, '|', stats, '|', cdcl, flush=True)
