# COPY of the auditor fixrun.py (scratchpad/auditor/v4, 12-28) with only the solver/own path made relative to this file.
# auditor's proposed exact run for PORTS=False: raw prefilter per port rows (mirror included), then the full
# lexicographic rule across all candidates whatever their ports
import sys
import os; sys.path[:0] = [os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', '..', '..', 'solver', 'own')]
import score_v4 as V
def sub(a, b): return all(x <= y for x, y in zip(a, b))
def lt(a, b): return sub(a, b) and a != b
def rawp(s, flip=False):
    p, (a, u, z), _ = V.resources(s, flip); return p, (a, u, a | z)
def run(S):
    Q = [rawp(s) for s in S]; by = {}
    for s, q in zip(S, Q):
        for r in (q, rawp(s, True)): by.setdefault(r[0], set()).add(r[1])
    F = {k: V.front(v) for k, v in by.items()}
    cand = [i for i in range(len(S)) if Q[i][1] in F[Q[i][0]]]
    R = {i: V.res(S[i]) for i in cand}; Mi = {i: V.res(S[i], True) for i in cand}
    lex = lambda A, B: lt(A[1], B[1]) or (A[1] == B[1] and lt(A[2], B[2]))
    keep = [i for i in cand if not any(lex(r, R[i]) for j in cand for r in (R[j], Mi[j]))]
    return keep, cand, R, Mi
