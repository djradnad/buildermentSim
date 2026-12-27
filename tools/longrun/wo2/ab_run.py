"""18.AB: run wo2 (C++) and exact_check every printed grid. Usage: ab_run.py BIN mode N H W [L] [args...]
Prints the binary's RESULT line plus 'grids G exact_ok K mismatches M'. Any mismatch on a mitm/fwd grid is a model bug."""
import sys, os, subprocess
R = os.environ.get('BMROOT') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
sys.path[:0] = [R, os.path.join(R, 'ownsolver', 'tests')]
from common import balancer_window, exact_check
binp, mode, N, H, W = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), int(sys.argv[5])
rest = sys.argv[6:]
def rows(key):
    return [int(v) for v in rest[rest.index(key) + 1].split(',')] if key in rest else list(range(N))
ins, outs = rows('--in'), rows('--out')
p = subprocess.Popen([binp, mode, str(N), str(H), str(W)] + rest, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
lines = []
for ln in p.stdout:                     # stream: every line is echoed at once, so a killed job keeps its log
    ln = ln.rstrip('\n'); lines.append(ln)
    if not (ln.startswith('GRID') or ln == 'END' or (len(ln) >= 2 and ln[:2] in ('B0', 'B1', 'B2', 'S0', 'S1', 'S2', 'I1', 'O1', '..'))):
        print(ln, flush=True)
p.wait()
win = balancer_window(N, N, W, H, ins, outs)
grids, ok, bad, i = 0, 0, 0, 0
shown = None
while i < len(lines):
    if lines[i].startswith('GRID'):
        rowsg = lines[i + 1:i + 1 + H]; i += H + 2
        g = {}
        for y, row in enumerate(rowsg):
            for x, c in enumerate(row.split()):
                if c != '..':
                    g[(x, y)] = c
        grids += 1
        r = exact_check(win, g)
        if r[0]:
            ok += 1; shown = shown or '\n'.join(rowsg)
        else:
            bad += 1; print('MISMATCH', r, '\n' + '\n'.join(rowsg))
    else:
        i += 1
if p.returncode:
    print('EXIT', p.returncode)
print('grids %d exact_ok %d mismatches %d' % (grids, ok, bad))
if shown:
    print(shown)
