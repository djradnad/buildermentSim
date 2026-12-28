"""compare.py RAW H REF: for each GRID block of REF (H rows, named on its GRID line), print 'COMPARE <name> found'
if it or its top/bottom mirror is among RAW's GRID blocks, else 'COMPARE <name> missing'; then the count of RAW
grids matching none of REF (up to mirror)."""
import sys
raw, H, ref = sys.argv[1], int(sys.argv[2]), sys.argv[3]
flip = {'0': '2', '2': '0'}


def blocks(path):
    L = open(path).read().splitlines()
    return [(L[i].split()[1] if len(L[i].split()) > 1 else str(i), tuple(tuple(L[i + 1 + y].split()) for y in range(H)))
            for i in range(len(L)) if L[i].startswith('GRID')]


def canon(g):
    m = tuple(tuple(c if c == '..' else c[0] + flip.get(c[1], c[1]) for c in r) for r in reversed(g))
    return min(g, m)


got = {canon(g) for _, g in blocks(raw)}
refs = blocks(ref)
for name, g in refs:
    print('COMPARE %s %s' % (name, 'found' if canon(g) in got else 'missing'))
print('COMPARE raw grids %d, matching none of the %d references: %d' % (len(got), len(refs), len(got - {canon(g) for _, g in refs})))
