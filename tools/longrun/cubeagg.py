"""Collect cube shard results from job logs for cubecheck.py.
  cubeagg.py TREE.json LOGDIR > results.txt
Every *.log in LOGDIR that carries a cube SCOPE line (or, if not INFEASIBLE, a --cube TREE i command) must name
TREE (compared by the last three path parts) and a leaf; its STATUS, UNCERTAIN and badreasons are read from the same
log. A log with an INFEASIBLE status but no SCOPE line, two logs for one leaf, or a SCOPE for another
tree is an error. Output: one line per leaf, "i STATUS UNCERTAIN u badreasons b log"."""
import os
import re
import sys


def strip(line):                                   # GitHub job logs prefix each line with a timestamp
    return re.sub(r'^\d{4}-\d\d-\d\dT[\d:.]+Z ', '', line.rstrip('\n'))


def main():
    tree, logdir = sys.argv[1], sys.argv[2]
    tail = os.path.normpath(tree).split(os.sep)[-3:]
    seen, errors = {}, []
    for name in sorted(os.listdir(logdir)):
        if not name.endswith('.log'):
            continue
        lines = [strip(l) for l in open(os.path.join(logdir, name), errors='replace')]
        scope = [l for l in lines if l.startswith('SCOPE cube ')]
        status = [l.split()[1] for l in lines if l.startswith('STATUS ')]
        if scope:
            m = re.match(r'SCOPE cube (\S+) leaf (\d+) only', scope[-1])
        else:                                      # not INFEASIBLE: the leaf from the command line, for the report
            if 'INFEASIBLE' in status:
                errors.append('%s: INFEASIBLE without a cube SCOPE line' % name)
                continue
            m = next((re.search(r'--cube (\S+) (\d+)', l) for l in lines if re.search(r'--cube \S+ \d+', l)), None)
            if not m:
                continue
        if not m or os.path.normpath(m.group(1)).split(os.sep)[-3:] != tail:
            errors.append('%s: names another tree' % name)
            continue
        leaf = int(m.group(2))
        if leaf in seen:
            errors.append('leaf %d in %s and %s' % (leaf, seen[leaf][1], name))
            continue
        tl = [l for l in lines if l.startswith('TIME ')]
        cl = [l for l in lines if l.startswith('CDCL ')]
        u = re.search(r'UNCERTAIN (\d+)', tl[-1]).group(1) if tl else '?'
        b = re.search(r'badreasons (\d+)', cl[-1]).group(1) if cl else '?'
        seen[leaf] = ('%d %s UNCERTAIN %s badreasons %s' % (leaf, status[-1] if status else '?', u, b), name)
    for leaf in sorted(seen):
        print(seen[leaf][0], seen[leaf][1])
    for e in errors:
        print('ERROR', e, file=sys.stderr)
    sys.exit(1 if errors else 0)


if __name__ == '__main__':
    main()
