"""CP-SAT (1 worker, presolve/linearization/probing off: cpsat_np) on a spec. Flows in whole 1/D units only."""
import json, os, sys, time
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..')
sys.path[:0] = [ROOT, os.path.join(ROOT, 'ownsolver', 'tests')]
from common import from_json
from bmsolver import model
from ortools.sat.python import cp_model
win = from_json(json.load(open(sys.argv[1])))
sv = cp_model.CpSolver()
p = sv.parameters
p.max_time_in_seconds, p.num_workers, p.log_search_progress = float(sys.argv[2]), 1, True
p.cp_model_presolve, p.linearization_level, p.cp_model_probing_level = False, 0, 0
mod = model.Model(win)
t = time.time(); st = sv.Solve(mod.m)
print(sv.StatusName(st), 'conflicts', sv.NumConflicts(), 'branches', sv.NumBranches(), 'time %.1f' % (time.time() - t), flush=True)
if st in (cp_model.OPTIMAL, cp_model.FEASIBLE):                  # the layout, one row per line ('..' empty)
    g = mod.grid(sv)
    print('GRID')
    print('\n'.join(''.join(g.get((x, y)) or '..' for x in range(win.W)) for y in range(win.H)), flush=True)
