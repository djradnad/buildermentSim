"""Coverage check for bmown cube trees (--cubegen), independent of bmown.
  cubecheck.py TREE.json [SUBTREE.json ...] [--results FILE]
Each tree must be one binary tree from node 0 in which every internal node has exactly the two children x_p = v
([p, v, 1]) and x_p != v ([p, v, 0]) on one (p, v), no root-to-leaf path is contradictory, and "leaves" lists exactly
the childless nodes in id order. Every assignment then follows exactly one root-to-leaf path.
A SUBTREE is a re-split of one leaf: it names "parent_tree" (one of the given trees, matched by its last three path
parts) and "parent_leaf", and its "root_lits" must equal that leaf's whole path (the parent tree's path, after the
paths above it); it carries the same stamp (spec, sha256, W, H, NT, NY, DS) as the first TREE, at most one
subtree splits any leaf, and its paths are checked for contradictions starting from the parent leaf's whole path.
The first TREE is the root (no parent).
--results FILE: lines "TREE i STATUS UNCERTAIN u badreasons b [log]". A leaf is closed when it has exactly one line,
INFEASIBLE with UNCERTAIN 0 and badreasons 0, or when its subtree has every leaf closed. The box is INFEASIBLE when
every leaf of the root tree is closed."""
import json
import os
import sys

STAMP = ('spec', 'sha256', 'W', 'H', 'NT', 'NY', 'DS')


def key(path):
    return tuple(os.path.normpath(path).split(os.sep)[-3:])


def add(facts, lit, where):
    """facts: p -> ('eq', v) or ('ne', set of v); returns a new dict with lit added"""
    p, v, eq = lit
    f = {q: (t, set(s) if t == 'ne' else s) for q, (t, s) in facts.items()}
    old = f.get(p)
    if eq == 1:
        assert old is None or (old[0] == 'ne' and v not in old[1]), '%s: contradictory path' % where
        f[p] = ('eq', v)
    else:
        assert old is None or old[0] == 'ne', '%s: x_%d already fixed' % (where, p)
        f[p] = ('ne', (old[1] if old else set()) | {v})
    return f


def leaf_path(tree, leaf):
    nodes, out, x = tree['nodes'], [], tree['leaves'][leaf]
    while nodes[x]['parent'] >= 0:
        out.append(nodes[x]['lit'])
        x = nodes[x]['parent']
    return out[::-1]


def check(tree, facts0=None, name='tree'):
    nodes = tree['nodes']
    assert [n['id'] for n in nodes] == list(range(len(nodes))), '%s: ids must be 0..M-1 in order' % name
    assert nodes[0]['parent'] == -1 and nodes[0]['lit'] is None, '%s: node 0 must be the root' % name
    seen = set()
    stack = [(0, facts0 or {})]
    while stack:
        x, facts = stack.pop()
        assert x not in seen, '%s: node %d reached twice' % (name, x)
        seen.add(x)
        kids = nodes[x]['children']
        if not kids:
            continue
        assert len(kids) == 2, '%s: node %d has %d children' % (name, x, len(kids))
        a, b = (nodes[k] for k in kids)
        assert a['parent'] == x and b['parent'] == x, '%s: node %d: child parent mismatch' % (name, x)
        la, lb = a['lit'], b['lit']
        assert la[:2] == lb[:2] and sorted([la[2], lb[2]]) == [0, 1], '%s: node %d: children %s %s' % (name, x, la, lb)
        for k, lit in ((kids[0], la), (kids[1], lb)):
            stack.append((k, add(facts, lit, '%s node %d' % (name, k))))
    assert seen == set(range(len(nodes))), '%s: nodes not in the tree: %s' % (name, sorted(set(range(len(nodes))) - seen))
    assert tree['leaves'] == [n['id'] for n in nodes if not n['children']], '%s: leaves list differs' % name


def main():
    argv = sys.argv[1:]
    res = None
    if '--results' in argv:
        i = argv.index('--results')
        res, argv = argv[i + 1], argv[:i] + argv[i + 2:]
    trees = {}
    for path in argv:
        assert key(path) not in trees, '%s given twice' % path
        trees[key(path)] = (path, json.load(open(path)))
    root = key(argv[0])
    rt = trees[root][1]
    assert 'parent_tree' not in rt, 'the first tree must be the root'
    sub = {}                                            # (tree key, leaf) -> subtree key
    for k, (path, t) in trees.items():
        if k == root:
            continue
        assert all(t.get(s) == rt.get(s) for s in STAMP), '%s: stamp differs from the root' % path
        pk, pl = key(t['parent_tree']), t['parent_leaf']
        assert pk in trees, '%s: parent %s not given' % (path, t['parent_tree'])
        assert 0 <= pl < len(trees[pk][1]['leaves']), '%s: parent leaf %d out of range' % (path, pl)
        assert (pk, pl) not in sub, 'leaf %d of %s split twice' % (pl, t['parent_tree'])
        sub[(pk, pl)] = k
    parent_of = {v: k for k, v in sub.items()}

    def full_path(k):                                   # the literals above tree k's root, root first
        if k == root:
            return []
        pk, pl = parent_of[k]
        return full_path(pk) + leaf_path(trees[pk][1], pl)

    def facts_for(k):
        f = {}
        for lit in full_path(k):
            f = add(f, lit, '%s: path above its root' % trees[k][0])
        return f

    def reaches_root(k, depth=0):
        assert depth < 64, 'parent chain too deep or cyclic'
        return k == root or reaches_root(parent_of[k][0], depth + 1)

    for k, (path, t) in trees.items():
        assert reaches_root(k), '%s: not under the root' % path
        if k != root:
            assert t.get('root_lits') == full_path(k), '%s: root_lits differ from the parent leaf path' % path
        check(t, facts_for(k), path)
    print('COVER ok: %d trees, %d leaves in the root tree' % (len(trees), len(rt['leaves'])))
    if res is None:
        return
    got = {}
    for line in open(res):
        w = line.split()
        if not w:
            continue
        k = key(w[0])
        assert k in trees, 'results name an unknown tree: %s' % w[0]
        lk = (k, int(w[1]))
        assert lk not in got, 'leaf %s listed twice' % (lk,)
        got[lk] = w[2:7] == ['INFEASIBLE', 'UNCERTAIN', '0', 'badreasons', '0']

    def closed(k, leaf):
        if (k, leaf) in sub:
            s = sub[(k, leaf)]
            return all(closed(s, i) for i in range(len(trees[s][1]['leaves'])))
        return got.get((k, leaf), False)

    open_leaves = [i for i in range(len(rt['leaves'])) if not closed(root, i)]
    print('RESULTS %s: %d of %d root leaves closed; open %s'
          % ('ok' if not open_leaves else 'OPEN', len(rt['leaves']) - len(open_leaves), len(rt['leaves']), open_leaves[:30]))
    sys.exit(1 if open_leaves else 0)


if __name__ == '__main__':
    main()
