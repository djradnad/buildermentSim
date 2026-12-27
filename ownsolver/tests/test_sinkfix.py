"""Regression: a tile on an output port that doesn't push across it gets no drain (flows() once gave it one).
A 4:4 4x13 tidy whose (0,10) is a belt facing N into an exit: dead in the game, so every check must refuse it."""
import json, os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, '..', '..'), HERE]
from common import from_json, parse_grid, exact_check, check_py

SPEC = {"name": "4:4 4x13 in[2, 3, 4, 5] out[7, 8, 9, 10]", "W": 4, "H": 13, "D": 12, "ncom": 4, "ports": [[0, 7, 1, "out", [3, 3, 3, 3]], [0, 8, 1, "out", [3, 3, 3, 3]], [0, 9, 1, "out", [3, 3, 3, 3]], [0, 10, 1, "out", [3, 3, 3, 3]], [3, 2, 3, "in", [12, 0, 0, 0]], [3, 3, 3, "in", [0, 12, 0, 0]], [3, 4, 3, "in", [0, 0, 12, 0]], [3, 5, 3, "in", [0, 0, 0, 12]]], "fixed": []}
DEAD = '''B2B1S1B1
I2S0B2B0
..B0I2B0
O2B0O1I1
S2B2S1S1
I2I2B2S1
O2B2B1I2
B1S2O2O2
B1B1S2B2
O1I1S0S2
B0O2B0S2
B0B3S3B2
B0B1S1B1'''
LIVE = '''B2O1I1B1
B2S0B2S0
I2B0I2B0
O2B0O1I1
S2B2S1S1
I2I2B2S1
O2B2B1I2
B1S2O2O2
B1B1S2B2
O1I1S0I2
B1O2B0..
B0S2B0O2
B0S1S1B1'''

def grid(t):
    return {p: v for p, v in parse_grid(t.strip()).items() if v}

def test_sinkfix():
    win = from_json(SPEC)
    assert exact_check(win, grid(LIVE))[0] and check_py(win, grid(LIVE))[0]
    assert not exact_check(win, grid(DEAD))[0]
    assert not check_py(win, grid(DEAD))[0]          # through bmsolver/check.py -> design.flows

if __name__ == '__main__':
    test_sinkfix()
    print('ok')
