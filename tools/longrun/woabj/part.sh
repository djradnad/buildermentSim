#!/bin/bash
# part.sh TIMEOUT ARGS...: one woabj part (BIN=./woabk: one woabk part) (RESEARCH 18.AE). Prints PART, the filtered output, EXIT (124: timeout),
# MAXRSS_MB and WALL, then exact_checks every printed grid (woe_check.py, with the part's --in/--out). ARGS start
# "mitm N H W". The verdict is woe_check's line 'grids G exact_ok G mismatches 0', never CHECK_EXIT.
t=$1; shift
read -r _ n h w _ <<< "$*"
io=$(grep -oE -- '--(in|out) [0-9,]+' <<< "$*" | tr '\n' ' ')
echo "== PART $*"
s=$SECONDS
python3 -c 'import resource, subprocess, sys
rc = subprocess.call(sys.argv[1:], stdout=open("raw.txt", "w"))
print("MAXRSS_MB %d" % (resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss // 1024), file=sys.stderr)
sys.exit(rc)' timeout "$t" "${BIN:-./woabj}" "$@" 2> rss.txt
echo "EXIT $? (124: timeout)"
grep -v '^GRID\|^END\|^[BSIO.][0-9.] ' raw.txt
cat rss.txt; echo "WALL $((SECONDS - s))"
echo "SUMMARY grids_printed $(grep -c '^GRID' raw.txt)"
if grep -q '^GRID' raw.txt; then
  BMROOT=$GITHUB_WORKSPACE timeout 900 python3 -I "$(dirname "$0")/woe_check.py" "$n" "$h" "$w" raw.txt $io; echo "CHECK_EXIT $?"
fi
