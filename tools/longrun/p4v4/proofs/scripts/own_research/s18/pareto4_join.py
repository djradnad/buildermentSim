"""Join per-option direct-search candidate files (pareto4.py --placements i,o --cands F) into the v4 like-groups.
  python3 -I pareto4_join.py OUT.jsonl LOG1 CANDS1 [LOG2 CANDS2 ...]
COMPLETE only if every option log has STATUS ALLDONE; prints the shown count (one per like-group)."""
import sys, os, json
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pareto4 import groups_v4, V
out, rest = sys.argv[1], sys.argv[2:]
S, complete = [], True
for lg, cf in zip(rest[::2], rest[1::2]):
    ok = any(l.startswith('OPTION') and 'STATUS ALLDONE' in l for l in open(lg))
    complete &= ok; S += [json.loads(l) for l in open(cf) if l.strip()]
    print('%s %s' % (lg, 'ALLDONE' if ok else 'NOT ALLDONE'))
keep, G = groups_v4(S) if S else ([], {})
with open(out, 'w') as fo:
    for g in sorted(G.values()): fo.write(json.dumps(dict(S[g[0]], gold=V.gold(S[g[0]]), members=len(g))) + '\n')
print('JOIN %s candidates %d kept %d shown %d' % ('COMPLETE' if complete else 'INCOMPLETE', len(S), len(keep), len(G)))
