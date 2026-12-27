"""Paired A/B timing of bmown flag sets: every spec x seed x config, one process at a time on one machine.

  python3 ownsolver/tests/abbench.py SPEC... [--timeout 600] [--seeds 1,2] [--configs 'base=;new=--phase']

--configs is a ';'-separated list of NAME=FLAGS. Prints one JSON line per run (spec, config, seed, status, time,
conflicts) and a summary per config (PAR-2 and the total of conflicts over the runs every config solved)."""
import argparse
import json
import os
import re
import subprocess
import time

BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'bmown')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('specs', nargs='+')
    ap.add_argument('--timeout', type=float, default=600)
    ap.add_argument('--seeds', default='1,2')
    ap.add_argument('--configs', default='base=')
    a = ap.parse_args()
    cfgs = [c.split('=', 1) for c in a.configs.split(';') if c]
    rows = []
    for spec in a.specs:
        for seed in a.seeds.split(','):
            for name, flags in cfgs:
                cmd = [BIN, spec, '--timeout', str(a.timeout), '--vnoise', seed] + flags.split()
                t = time.time()
                out = subprocess.run(cmd, capture_output=True, text=True).stdout
                st = re.search(r'^STATUS (\w+)', out, re.M)
                cf = re.search(r'conflicts (\d+)', out)
                r = dict(spec=os.path.basename(spec), config=name, seed=int(seed), status=st.group(1) if st else 'ERROR',
                         time=round(time.time() - t, 2), conflicts=int(cf.group(1)) if cf else None)
                rows.append(r)
                print(json.dumps(r), flush=True)
    for name, _ in cfgs:
        mine = [r for r in rows if r['config'] == name]
        par2 = sum(r['time'] if r['status'] in ('FOUND', 'INFEASIBLE') else 2 * a.timeout for r in mine)
        both = [(r['spec'], r['seed']) for r in mine
                if all(q['status'] in ('FOUND', 'INFEASIBLE') for q in rows if (q['spec'], q['seed']) == (r['spec'], r['seed']))]
        conf = sum(r['conflicts'] or 0 for r in mine if (r['spec'], r['seed']) in both)
        print('SUMMARY %s PAR2 %.1f conflicts_on_common %d' % (name, par2, conf), flush=True)


if __name__ == '__main__':
    main()
