"""Download game blueprints by code and print each belt-family layout as grid rows (2 chars per tile, '..' empty),
in the turn it was stored. Usage: python tools/longrun/bpget.py CODE ..."""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', '..', 'site', 'tools'))
import blueprints as B
KIND = {v: k for k, v in B.CODE_ID.items()}
for code in sys.argv[1:]:
    rows = [r for r in B.download(code) if r[0] in KIND]
    x0, y0 = min(r[1] for r in rows), min(r[2] for r in rows)
    W, H = max(r[1] for r in rows) - x0 + 1, max(r[2] for r in rows) - y0 + 1
    g = {(r[1] - x0, r[2] - y0): KIND[r[0]] + str(r[3] & 3) for r in rows}
    print('BP %s %dx%d %s' % (code, W, H, ' / '.join(''.join(g.get((x, y), '..') for x in range(W)) for y in range(H))), flush=True)
