#!/bin/bash
# Exact census rerun (RESEARCH 18.G2 (i)): netenum_x N M S for S = 0..SMAX, each within TIMEOUT s. Per S: the
# enumerator's status line and SUMMARY census N M S status COMPLETE|TIMEOUT rc RC networks K sorted_sha256 H (of the sorted network lines).
# usage: run.sh N M SMAX TIMEOUT
set -u
d=$(dirname "$0"); gcc -O2 -o nx "$d/netenum_x.c" -lm || exit 1
for s in $(seq 0 "$3"); do
  ./nx "$1" "$2" "$s" "$4" > nets.txt 2> err.txt; rc=$?
  grep '^#' nets.txt; cat err.txt
  st=$(grep -q '^# status COMPLETE' nets.txt && echo COMPLETE || echo TIMEOUT)
  echo "SUMMARY census $1 $2 $s status $st rc $rc networks $(grep -vc '^#' nets.txt) sorted_sha256 $(grep -v '^#' nets.txt | LC_ALL=C sort | sha256sum | cut -d' ' -f1)"
done
