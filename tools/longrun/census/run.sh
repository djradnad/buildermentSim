#!/bin/bash
# Exact census rerun (RESEARCH 18.G2 (i)): netenum_x N M S for S = 0..SMAX, each within TIMEOUT s. Per S: the
# enumerator's status line, the network lines sorted and prefixed "NET " (only the first 20000 when they exceed 1.5 MB),
# and SUMMARY census N M S status COMPLETE|TIMEOUT rc RC networks K sorted_sha256 H (of the sorted network lines).
# Shard mode (RESEARCH 18.M (a)): one level S only, one shard of its search (see netenum_x.c); the network lines carry
# their canonical key " | c: ...", and SUMMARY ends with shard ... keys U keys_sha256 H (of the sorted distinct keys).
# A level is COMPLETE only when every shard is; its census is the union of the shards' keys.
# usage: run.sh N M SMAX TIMEOUT
#        run.sh N M S shard K i depth d [sub K2 i2 depth d2] TIMEOUT
set -u
d=$(dirname "$0"); gcc -O2 -o nx "$d/netenum_x.c" -lm || exit 1
level() {   # level S TIMEOUT [shard args]
  local s=$1 t=$2; shift 2
  ./nx "$N" "$M" "$s" "$t" "$@" > nets.txt 2> err.txt; rc=$?
  grep '^#' nets.txt; cat err.txt
  if [ "$(grep -v '^#' nets.txt | wc -c)" -le 1500000 ]; then grep -v '^#' nets.txt | LC_ALL=C sort | sed 's/^/NET /'
  else echo "NET list over 1.5 MB: first 20000 lines (sorted) only"; grep -v '^#' nets.txt | LC_ALL=C sort | head -n 20000 | sed 's/^/NET /'; fi
  st=$(grep -q '^# status COMPLETE' nets.txt && echo COMPLETE || echo TIMEOUT)
  ex=""
  if [ $# -gt 0 ]; then
    keys=$(grep -v '^#' nets.txt | sed 's/.*| c://' | LC_ALL=C sort -u)
    ex=" $* keys $(grep -c . <<< "$keys") keys_sha256 $(sha256sum <<< "$keys" | cut -d' ' -f1)"
  fi
  echo "SUMMARY census $N $M $s status $st rc $rc networks $(grep -vc '^#' nets.txt) sorted_sha256 $(grep -v '^#' nets.txt | LC_ALL=C sort | sha256sum | cut -d' ' -f1)$ex"
}
N=$1; M=$2
if [ $# -gt 4 ]; then level "$3" "${@: -1}" "${@:4:$#-4}"
else for s in $(seq 0 "$3"); do level "$s" "$4"; done; fi
