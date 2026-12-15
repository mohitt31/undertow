#!/bin/sh
# Runs on the QNX target. Writes one JSON object per line to $OUT.
# CPU map for a 4-vCPU guest on 2 physical cores with SMT (0,1 and 2,3 are pairs):
#   0 victim | 1 nearly idle, shares the victim's core | 2 blk | 3 other clients
# usage: experiment.sh BIN_DIR OUT RUNS PAIRS EPOCH_MS "MAP_MIB ..." BUDGET_MIB_S
B=${1:-/data/ut}; OUT=${2:-/data/ut/results.jsonl}; RUNS=${3:-5}; PAIRS=${4:-60}; EP=${5:-200}; MAPS=${6:-"4 64"}; BUD=${7:-50}
PIDS=""
launch() { $B/work "$@" & PIDS="$PIDS $!"; }
halt_all() { for p in $PIDS; do kill -CONT $p; kill -KILL $p; done 2>/dev/null; PIDS=""; sleep 1; }
trap halt_all EXIT INT TERM
stack() { # $1 camera KiB per request, $2 victim map MiB
  $B/undertow init >/dev/null
  launch victim 0 50 $2; launch blk 2 20; sleep 1; launch store 3 20; sleep 1
  launch client 3 10 camera $1 4000 7
  launch client 3 10 logger 16 10000 11
  launch spin 3 9 planner 300 4000 7
  sleep 2
}
rec() { echo "{\"scenario\":\"$1\",\"run\":$2,\"map_mib\":$3,\"r\":$4}" >>$OUT; }
: >$OUT
r=1
while [ $r -le $RUNS ]; do
  for m in $MAPS; do
    stack 8192 $m
    rec culprit $r $m "$($B/undertow blame $PAIRS $EP $((r+100)) camera logger planner)"
    rec bound $r $m "$($B/undertow bound 20 1000 $((r+200)) camera=$BUD)"
    rec ping_free $r $m "$($B/work ping 1 45 brake 300)"
    $B/undertow hold camera 6 & h=$!; sleep 1
    rec ping_held $r $m "$($B/work ping 1 45 brake 300)"; wait $h
    halt_all
    stack 1 $m
    rec placebo $r $m "$($B/undertow blame $PAIRS $EP $((r+300)) camera logger planner)"
    halt_all; echo "run $r map $m done"
  done
  r=$((r+1))
done
