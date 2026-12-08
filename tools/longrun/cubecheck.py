"""Coverage check for a bmown cube tree (--cubegen), independent of bmown.
  cubecheck.py TREE.json [--results FILE]
Checks that the nodes form one binary tree from node 0, that every internal node has exactly the two children
x_p = v ([p, v, 1]) and x_p != v ([p, v, 0]) on one (p, v), that no root-to-leaf path is contradictory, and that
"leaves" lists exactly the childless nodes in id order. Every assignment then follows exactly one root-to-leaf path,
so the box is INFEASIBLE if every leaf is. --results FILE: one line per shard, "i STATUS UNCERTAIN u badreasons b"
(leaf index i); it passes only if every leaf has exactly one line and every line is INFEASIBLE 0 0."""
import json
import sys


def check(tree):
    nodes = tree['nodes']
    assert [n['id'] for n in nodes] == list(range(len(nodes))), 'ids must be 0..M-1 in order'
    assert nodes[0]['parent'] == -1 and nodes[0]['lit'] is None, 'node 0 must be the root'
    seen = set()
    stack = [(0, {})]                                   # node, path facts: p -> ('eq', v) or ('ne', set of v)
    while stack:
        x, facts = stack.pop()
        assert x not in seen, 'node %d reached twice' % x
        seen.add(x)
        kids = nodes[x]['children']
        if not kids:
            continue
        assert len(kids) == 2, 'node %d: %d children' % (x, len(kids))
        a, b = (nodes[k] for k in kids)
        assert a['parent'] == x and b['parent'] == x, 'node %d: child parent mismatch' % x
        la, lb = a['lit'], b['lit']
        assert la[:2] == lb[:2] and sorted([la[2], lb[2]]) == [0, 1], 'node %d: children %s %s' % (x, la, lb)
        p, v = la[0], la[1]
        for k, lit in ((kids[0], la), (kids[1], lb)):
            f = {q: (t, set(s) if t == 'ne' else s) for q, (t, s) in facts.items()}
            if lit[2] == 1:
                old = f.get(p)
                assert old is None or (old[0] == 'ne' and v not in old[1]), 'node %d: contradictory path' % k
                f[p] = ('eq', v)
            else:
                old = f.get(p)
                assert old is None or old[0] == 'ne', 'node %d: x_%d already fixed' % (k, p)
                f[p] = ('ne', (old[1] if old else set()) | {v})
            stack.append((k, f))
    assert seen == set(range(len(nodes))), 'nodes not in the tree: %s' % sorted(set(range(len(nodes))) - seen)
    leaves = [n['id'] for n in nodes if not n['children']]
    assert tree['leaves'] == leaves, 'leaves list differs from the childless nodes'
    return leaves


def main():
    tree = json.load(open(sys.argv[1]))
    leaves = check(tree)
    print('COVER ok: %d nodes, %d leaves' % (len(tree['nodes']), len(leaves)))
    if '--results' in sys.argv:
        got = {}
        for line in open(sys.argv[sys.argv.index('--results') + 1]):
            w = line.split()
            if not w:
                continue
            i = int(w[0])
            assert i not in got, 'leaf %d listed twice' % i
            got[i] = w[1:6]
        assert sorted(got) == list(range(len(leaves))), 'results do not cover leaves 0..%d' % (len(leaves) - 1)
        bad = [i for i, w in got.items() if w != ['INFEASIBLE', 'UNCERTAIN', '0', 'badreasons', '0']]
        print('RESULTS %s: %d leaves, %d not INFEASIBLE with UNCERTAIN 0 and badreasons 0 %s'
              % ('ok' if not bad else 'FAIL', len(got), len(bad), bad[:20]))
        sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
