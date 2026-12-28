"""Space score v4, prototype (john 12-28 14:58Z: lanes are per direction, because opposite tunnels can share a tile;
 layouts are compared whatever their input and output rows). From v3 (john 12-28 13:29Z): count only space that a neighbour outside the box could really use.
 surface  an empty tile is usable if it is joined to the outside through empty tiles, or lies in a pocket that an outside
          hop can both land in and leave from (so a lone enclosed tile never is). Everything else counts as occupied.
 under    a lane (tile, direction) is usable only if some hop made of new pieces can run through it: entrance and exit on
          usable tiles, a usable tile behind the entrance and after the exit, 1..7 tiles apart, no lane tile covered.
 clean    a tile is clean if it is usable and no open splitter side pushes into it (compared as: not clean).
 The tiles just outside the box at the inputs and outputs hold this layout's own belts.
A beats B (any port rows in the box, up to the top/bottom mirror) when each usable-space plane of A is a subset of B's and one is
proper, or when those are equal and the same holds for the planes of really occupied tiles and lanes.
Like-solves: same three usable-space planes: shown = lowest gold, then
fewest pieces, then outputs nearest to the input rows. Any port rows in the box."""
import sys
from bmsolver.score import resources as _resources,cells,accepts,DX
GOLD=dict(B=4,S=10,I=10,O=10,T=500);REACH=7;M=REACH+2
PORTS=False   # True: only compare layouts with the same input and output rows (as v3)
def resources(s,flip=False):
    """as bmsolver.score.resources, but the under plane holds (tile, direction)"""
    p,(a,_,z),*x=(*_resources(s,flip),None)
    g=cells(s);H=len(s['grid']);W=len(s['grid'][0])//2
    if flip: g={(x_,H-1-y):c[0]+str({0:2,2:0}.get(int(c[1]),int(c[1]))) for (x_,y),c in g.items()}
    u=set()
    for (x_,y),c in g.items():
        if c[0]!='I': continue
        d=int(c[1]);t=[(x_,y)];q=(x_,y)
        for _k in range(REACH):
            q=(q[0]+DX[d][0],q[1]+DX[d][1]);t.append(q)
            if g.get(q)=='O%d'%d: u|={(v,d) for v in t};break
    return p,(a,frozenset(u),z),None
def res(s,flip=False):
    p,(surf,under,spill),_=resources(s,flip)
    H=len(s['grid']);W=len(s['grid'][0])//2
    port={(x-DX[d][0],y-DX[d][1]) for x,y,d in p[0]}|{(x+DX[d][0],y+DX[d][1]) for x,y,d in p[1]}
    inside=lambda q:0<=q[0]<W and 0<=q[1]<H
    use={(x,y) for x in range(-M,W+M) for y in range(-M,H+M) if not inside((x,y))}-port
    empt={(x,y) for x in range(W) for y in range(H)}-surf
    comps=[]
    left=set(empt)
    while left:
        st=[left.pop()];c=set(st);op=False
        while st:
            q=st.pop()
            for dx,dy in DX:
                r=(q[0]+dx,q[1]+dy)
                if r in left: left.discard(r);c.add(r);st.append(r)
                elif r in use and not inside(r): op=True
        if op: use|=c
        else: comps.append(c)
    def hops(A,B):
        """lanes of every hop from A to B (entrance fed from A, exit pushing into B)"""
        for e in A:
            for d,(dx,dy) in enumerate(DX):
                if (e[0]-dx,e[1]-dy) not in A or (e,d) in under: continue
                t=[(e,d)];q=e
                for _ in range(REACH):
                    q=(q[0]+dx,q[1]+dy)
                    if (q,d) in under: break
                    t.append((q,d))
                    if q in B and (q[0]+dx,q[1]+dy) in B: yield t
    ch=True
    while ch and comps:
        ch=False
        for c in list(comps):
            if len(c)>1 and next(hops(use,c),None) and next(hops(c,use),None): use|=c;comps.remove(c);ch=True
    lanes=set()
    near={q for q in use if -M<q[0]<W+M-1 and -M<q[1]<H+M-1}
    for t in hops(near,near): lanes.update(z for z in t if inside(z[0]))
    box={(x,y) for x in range(W) for y in range(H)}
    return p if PORTS else 0,(frozenset(box-use),frozenset({(q,a) for q in box for a in range(4)}-lanes),frozenset(box-use)|spill),(frozenset(surf),under,frozenset(surf)|spill)
def gold(s): return sum(GOLD[c[0]] for c in cells(s).values())
def off(s): return abs(sum(p[1] for p in s['ins'])/len(s['ins'])-sum(p[1] for p in s['outs'])/len(s['outs']))
def front(V):
    """the triples no other triple of V is a proper subset of"""
    f=[]
    for a in sorted(V,key=lambda a:sum(map(len,a))):
        if not any(b[0]<=a[0] and b[1]<=a[1] and b[2]<=a[2] for b in f): f.append(a)
    return set(f)
def raw(s,flip=False):
    p,(a,u,z),_=resources(s,flip);return p if PORTS else 0,(a,u,a|z)
def run(S):
    # raw step first: usable space only grows when real space is freed, so this drops nothing the full rule keeps
    by={};Q=[raw(s) for s in S]
    for s,q in zip(S,Q):
        for r in (q,raw(s,True)): by.setdefault(r[0],set()).add(r[1])
    F={k:front(v) for k,v in by.items()}
    cand=[i for i in range(len(S)) if Q[i][1] in F[Q[i][0]]]
    memo={}
    def full(i,flip):
        k=raw(S[i],flip)
        if k not in memo: memo[k]=res(S[i],flip)
        return memo[k]
    R={i:full(i,False) for i in cand};Mi={i:full(i,True) for i in cand};E={}
    for i in cand:
        for r in (R[i],Mi[i]): E.setdefault(r[0],set()).add(r[1])
    E={k:front(v) for k,v in E.items()}
    keep=[i for i in cand if R[i][1] in E[R[i][0]]]
    norm=lambda A:min(tuple(tuple(sorted(p)) for p in a) for a in A)
    G={}
    for i in keep: G.setdefault(norm((R[i][1],Mi[i][1])),[]).append(i)
    key=lambda i:(gold(S[i]),len(cells(S[i])),off(S[i]),i)
    return keep,sorted((sorted(g,key=key) for g in G.values()),key=lambda g:g[0]),R,Mi
