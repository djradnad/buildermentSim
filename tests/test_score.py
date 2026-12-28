"""The space score (bmsolver/score.py, john's v4): lanes per direction, and layouts compared whatever their port rows.

Run with: python -m pytest tests/test_score.py   (or python tests/test_score.py)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from bmsolver import score  # noqa: E402


def solve(grid, ins, outs):
    return {'grid': grid, 'ins': ins, 'outs': outs}


def test_opposite_tunnels_share_tiles():
    # an eastward tunnel on row 0 and a westward one on row 0 over the same tiles: two lanes per tile, not one
    s = solve(['I3O1B1B1I1O3'], [], [])
    _, (_, under, _) = score.resources(s)
    assert {(0, 0, 3), (1, 0, 3)} <= {(x, y, d) for (x, y), d in under}
    east = solve(['I3B1B1O3'], [], [])
    west = solve(['O1B1B1I1'], [], [])
    both = score.resources(east)[1][1] | score.resources(west)[1][1]
    assert len(both) == 8 and {d for _, d in both} == {1, 3}


def test_lanes_counted_per_direction():
    s = solve(['....', '....'], [], [])
    _, lanes, _ = score.planes(s)
    assert lanes <= 4 * 4 * 2
    _, (_, nl, _) = score.used(s)
    assert all(d in range(4) for _, d in nl)


def test_real_planes_only_prefilter_within_the_same_ports():
    # the auditor's 5x3 family: across port rows a smaller real plane does not mean less used space, so the real-plane
    # step may only compare layouts with the same ports; the direct order keeps 1, 2, 3 and 4
    fam = [(['B2......S3', 'S0O0S3O2T3', 'I3B1B2S2S3'], [[4, 2, 1]], [[0, 2, 1]]),
           (['..........', 'S0O0..O2..', 'I3B1B2S2..'], [[4, 0, 1]], [[0, 2, 1]]),
           (['B2......S3', 'S0O0S3O2T3', 'I3B1..S2S3'], [[4, 2, 1]], [[0, 2, 1]]),
           (['B2........', 'S0O0S3O2..', '..B1..S2S3'], [[4, 1, 1]], [[0, 1, 1]]),
           (['..........', '....S3O2..', 'I3..B2S2S3'], [[4, 2, 1]], [[0, 2, 1]]),
           (['B2......S3', 'S0O0S3O2T3', 'I3B1B2S2S3'], [[4, 0, 1]], [[0, 2, 1]])]
    assert score.Score([solve(*f) for f in fam]).kept == [1, 2, 3, 4]


def site_list(name):
    import json
    root = os.path.join(os.path.dirname(__file__), '..', 'site', 'solves')
    d = json.load(open(os.path.join(root, name + '.json')))
    es = []
    for s in d['solves']:
        es.append(s)
        es.extend(s.get('same', []))
    if d.get('beaten_file'):
        es.extend(json.load(open(os.path.join(root, d['beaten_file'])))['solves'])
    return es


def test_v5_groups_hide_only_behind_cheaper_with_no_fewer_empty_tiles():
    # john's v5 counts: 3:3 18x3 shows 2, 10x4 shows 4; a hidden layout costs no less and has no more empty tiles
    for name, shown in (('33_18x3', 2), ('33_10x4', 4)):
        es = site_list(name)
        G = score.Score(es).like_groups()
        assert len(G) == shown
        for q in G:
            for i in q[1:]:
                assert score.gold(es[i]) >= score.gold(es[q[0]])
                assert score.empty_tiles(es[i]) <= score.empty_tiles(es[q[0]])


def test_two_by_seven_shows_one():
    # john's v4 count for the 2:2 2x7 list: one layout shown
    import json
    root = os.path.join(os.path.dirname(__file__), '..', 'site', 'solves')
    d = json.load(open(os.path.join(root, '22_2x7.json')))
    es = []
    for s in d['solves']:
        es.append(s)
        es.extend(s.get('same', []))
    if d.get('beaten_file'):
        es.extend(json.load(open(os.path.join(root, d['beaten_file'])))['solves'])
    assert len(es) == 5
    assert len(score.Score(es).like_groups()) == 1
    assert site_list('22_2x7') and len(site_list('22_2x7')) == 5


if __name__ == '__main__':
    for k, f in list(globals().items()):
        if k.startswith('test_'):
            f()
    print('ok')


def test_shown_order_is_total_and_cheapest_first():
    # the Map shows cheapest first (gold, pieces, outputs nearest the inputs, then the grid rows): 18x3 opens with
    # john's 318-gold layout. The key is total before the index is reached (the grids differ), so the order of the
    # shown layouts does not depend on the order of the list (which one of a tie stands in front still does, as in v5)
    import json
    for name in ('33_18x3', '33_10x4', '44_5x10'):
        es = site_list(name)
        sc = score.Score(es)
        r = [sc.rank(i)[:4] for i in range(len(es))]
        assert len(set(r)) == len(r)                                  # total without the index
        shown = [tuple(es[q[0]]['grid']) for q in sorted(sc.like_groups(), key=lambda q: sc.rank(q[0]))]
        site = [tuple(s['grid']) for s in json.load(open(os.path.join(
            os.path.dirname(__file__), '..', 'site', 'solves', name + '.json')))['solves']]
        assert site == shown
        gs = [score.gold(es[q[0]]) for q in sorted(sc.like_groups(), key=lambda q: sc.rank(q[0]))]
        assert gs == sorted(gs)
    assert score.gold(site_list('33_18x3')[0]) == 318
