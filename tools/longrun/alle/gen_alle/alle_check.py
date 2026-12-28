"""18.AH: in-job summary of an ALLE=1 woabk_T_A output (the job log is cut at 2 MB, so the job prints this itself).
Prints:
  ALLECHECK grids G distinct D exact_ok K mismatches M sha256(sorted distinct grids) S
  EXPECT 8jyy9y <found|MISSING> (the pin grid or its top/bottom mirror among the printed grids)
  NORMAL distinct necessity-only normal forms F (one per mirror pair), known forms present: list
  FORM k ROW|ROW|ROW  each of those forms, sorted (two characters a tile, rows top to bottom)
Usage: python3 -I alle_check.py OUT.txt PIN.txt [KNOWN.json]   (3:3, H 3, W from the grids)"""
import sys, os, json, hashlib
sys.path[:0] = [os.path.dirname(os.path.abspath(__file__)), os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")]   # necform.py (s18/); BMROOT env = repo root
from necform import normalize, nec_ok, balancer_window, exact_check
from bmsolver.pieces import mirror_code
out, pinf = sys.argv[1], sys.argv[2]; known = sys.argv[3] if len(sys.argv) > 3 else None
H = 3
L = open(out).read().splitlines(); grids = []; i = 0
while i < len(L):
    if L[i].startswith('GRID'): grids.append(tuple(' '.join(L[i + 1 + k].split()) for k in range(H))); i += H + 1
    else: i += 1
D = sorted(set(grids)); W = len(D[0].split()[0:]) if False else (len(D[0][0].split()) if D else 0)
win = balancer_window(3, 3, W, H, [0, 1, 2], [0, 1, 2]) if D else None
todict = lambda g: {(x, y): c for y, row in enumerate(g) for x, c in enumerate(row.split()) if c != '..'}
rows = lambda g: tuple(' '.join(g.get((x, y), '..') for x in range(W)) for y in range(H))
mir = lambda g: {(x, H - 1 - y): mirror_code(c, 'y') for (x, y), c in g.items()}
ok = bad = 0; nf = set()
for g in D:
    t = todict(g)
    if exact_check(win, t)[0]: ok += 1
    else: bad += 1; continue
    h = normalize(t, win)
    if not nec_ok(h, win): nf.add(min(rows(h), rows(mir(h))))
sha = hashlib.sha256('\n'.join('|'.join(g) for g in D).encode()).hexdigest()
print('ALLECHECK grids %d distinct %d exact_ok %d mismatches %d sha256 %s' % (len(grids), len(D), ok, bad, sha))
pin = tuple(' '.join(l.split()) for l in open(pinf).read().splitlines() if l.strip())
pm = rows(mir(todict(pin))) if W else None
print('EXPECT 8jyy9y %s' % ('found' if (pin in set(D) or pm in set(D)) else 'MISSING'))
pres = []
if known:
    for j, s in enumerate(json.load(open(known))['solves']):
        g = tuple(' '.join(r[k:k + 2] for k in range(0, len(r), 2)) for r in s['grid'])
        if g in nf or rows(mir(todict(g))) in nf: pres.append(j + 1)
print('NORMAL distinct necessity-only normal forms %d (one per mirror pair), known forms present: %s' % (len(nf), pres))
for k, f in enumerate(sorted(nf)):
    print('FORM %d %s' % (k + 1, '|'.join(r.replace(' ', '') for r in f)))
