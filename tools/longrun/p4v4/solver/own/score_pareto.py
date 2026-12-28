"""Prototype of john's 12-28 granular score: A beats B (same box, same ports, up to the top/bottom mirror) when A's used
resources are a subset of B's in all three planes, which are never traded against each other:
  surface  tiles with a piece        under  (tile, axis) covered by an underground line, ends included
  spill    tiles outside the box or empty tiles that an open splitter side pushes into
and either one of them is a proper subset, or all are equal and A has fewer corner (one-output) splitters."""
import json,sys
DX=[(0,-1),(-1,0),(0,1),(1,0)]
def cells(s): return {(x,y):r[2*x:2*x+2] for y,r in enumerate(s['grid']) for x in range(len(r)//2) if r[2*x:2*x+2]!='..'}
def acc(c,d): return c[0]=='B' and int(c[1])!=(d+2)%4 or c[0] in 'SIT' and int(c[1])==d
def res(s,flip=False):
    g=cells(s);H=len(s['grid']);W=len(s['grid'][0])//2
    ins=[tuple(p) for p in s['ins']];outs={tuple(p) for p in s['outs']}
    if flip:
        f=lambda d:{0:2,2:0}.get(d,d)
        g={(x,H-1-y):c[0]+str(f(int(c[1]))) for (x,y),c in g.items()}
        ins=[(x,H-1-y,f(d)) for x,y,d in ins];outs={(x,H-1-y,f(d)) for x,y,d in outs}
    under=set();spill=set();corner=0
    for (x,y),c in g.items():
        d=int(c[1])
        if c[0]=='I':
            t=[(x,y)];q=(x,y)
            while True:
                q=(q[0]+DX[d][0],q[1]+DX[d][1]);t.append(q)
                if g.get(q)=='O%d'%d: under|={(p,d%2) for p in t};break
                if not(0<=q[0]<W and 0<=q[1]<H): break
        if c[0]=='S':
            n=0
            for e in range(4):
                if e==(d+2)%4: continue
                q=(x+DX[e][0],y+DX[e][1])
                if (x,y,e) in outs or q in g and acc(g[q],e): n+=1
                elif q not in g: spill.add(q)
            corner+=n==1
    return (tuple(sorted(ins)),tuple(sorted(outs))),(frozenset(g),frozenset(under),frozenset(spill)),corner
def beats(a,b):
    return a[0]==b[0] and all(p<=q for p,q in zip(a[1],b[1])) and (a[1]!=b[1] or a[2]<b[2])
if __name__=='__main__':
    for f in sys.argv[1:]:
        S=json.load(open(f))['solves'];R=[res(s) for s in S];M=[res(s,True) for s in S]
        print(f.split('/')[-1],len(S))
        for i in range(len(S)):
            by=[j+1 for j in range(len(S)) if j!=i and (beats(R[j],R[i]) or beats(M[j],R[i]))]
            print('  #%d'%(i+1),'empty',len(S[i]['grid'])*len(S[i]['grid'][0])//2-len(R[i][1][0]),'under',len(R[i][1][1]),'spill',len(R[i][1][2]),'corner',R[i][2],'beaten by' if by else '',by or '')
