"""expect.py RAW H ID: print every GRID block of a woabj/woabk RAW output (H rows each), then 'EXPECT found ID' if the
catalogue grid ID (or its top/bottom mirror) is among them, else 'EXPECT missing ID'."""
import json, os, sys
raw, H, cid = sys.argv[1], int(sys.argv[2]), sys.argv[3]
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
want = next(d['grid'] for d in json.load(open(os.path.join(root, 'site', 'catalogue.json')))['designs'] if d['id'] == cid)
want = [[r[i:i + 2] for i in range(0, len(r), 2)] for r in want]
flip = {'0': '2', '2': '0'}
mirror = [[c if c == '..' else c[0] + flip.get(c[1], c[1]) for c in r] for r in reversed(want)]
L = open(raw).read().splitlines()
grids = [[L[i + 1 + y].split() for y in range(H)] for i in range(len(L)) if L[i].startswith('GRID')]
for i, g in enumerate(grids):
    print('HITGRID %d' % i); print('\n'.join(' '.join(r) for r in g))
print('EXPECT %s %s (%d grids)' % ('found' if want in grids or mirror in grids else 'missing', cid, len(grids)))
