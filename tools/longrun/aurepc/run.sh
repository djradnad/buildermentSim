#!/bin/bash
# run.sh TIMEOUT ARGS...: one aurepc process (it may hold several shards). Prints aurepc's output, then EXIT (124: timeout,
# other non-zero: killed / out of memory / abort), MAXRSS_MB and WALL. If the run wrote hits.grids (option --hits
# hits.grids), every grid is exact_checked; EXPECT_GRID (env) names a grid that must be among them.
t=$1; shift
d=$(dirname "$0")
s=$SECONDS
python3 -c 'import resource, subprocess, sys
rc = subprocess.call(sys.argv[1:], stdout=open("raw.txt", "w"))
print("MAXRSS_MB %d" % (resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss // 1024), file=sys.stderr)
sys.exit(rc if rc >= 0 else 128 - rc)' timeout "$t" ./aurepc "$@" 2> err.txt
echo "EXIT $? (124: timeout)"
cat raw.txt; cat err.txt; echo "WALL $((SECONDS - s))"
if [ -s hits.grids ]; then python3 "$d/chk.py" hits.grids raw.txt ${EXPECT_GRID:+--expect "$EXPECT_GRID"}; fi
