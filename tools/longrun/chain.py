"""A find at a loose box, then band-LNS from it in the same job (RESEARCH 10.11 F7): different bmown seeds give
different networks, so LNS starts from mixing orders one fixed seed cannot reach.
  chain.py SPEC TIMEOUT SEED [lns.py args]
bmown runs on SPEC with --vnoise SEED for up to TIMEOUT s; a FOUND grid is the seed of ownsolver/lns.py SPEC (which
re-checks it exactly before it starts), with the remaining arguments."""
import json, os, subprocess, sys, tempfile
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
spec, timeout, seed, rest = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]
o = subprocess.run([os.path.join(ROOT, 'ownsolver', 'bmown'), spec, '--timeout', timeout, '--vnoise', seed],
                   capture_output=True, text=True).stdout
print(o, flush=True)
lines = o.splitlines()
if not lines or lines[0] != 'STATUS FOUND':
    sys.exit('no find')
grid = lines[1:1 + json.load(open(spec))['H']]
with tempfile.NamedTemporaryFile('w', suffix='.txt', delete=False) as f:
    f.write('\n'.join(grid) + '\n')
sys.exit(subprocess.run([sys.executable, os.path.join(ROOT, 'ownsolver', 'lns.py'), spec, f.name] + rest).returncode)
