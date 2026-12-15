#!/bin/sh
# Runs on the QNX target. Writes one JSON object per line to $OUT.
# CPU map for a 4-vCPU guest on 2 physical cores with SMT (0,1 and 2,3 are pairs):
#   0 critical task | 1 storage driver, shares the critical task's core and L2 cache
#   3 camera, logger, planner, file service | 2 empty, or the driver when "apart"
# usage: experiment.sh [BIN_DIR] [OUT] [RUNS] [PAIRS] [BLOCKS] [BUDGET_MIB_S]
B=${1:-/data/ut}; OUT=${2:-/data/ut/results.jsonl}; RUNS=${3:-8}; PAIRS=${4:-40}; BLOCKS=${5:-12}; BUD=${6:-50}; EP=200
PIDS=""
launch() { $B/work "$@" & PIDS="$PIDS $!"; }
halt_all() { for p in $PIDS; do kill -CONT $p; kill -KILL $p; done 2>/dev/null; PIDS=""; sleep 1; }
trap halt_all EXIT INT TERM
stack() { # $1 camera KiB per request, $2 driver CPU
  $B/undertow init >/dev/null
  launch victim 0 50 0.25 16384; launch blk $2 20; sleep 1; launch store 3 20; sleep 1
  launch client 3 10 camera $1 4000 7
  launch client 3 10 logger 16 10000 11
  launch spin 3 9 planner 300 4000 7
  sleep 2
}
rec() { echo "{\"scenario\":\"$1\",\"run\":$2,\"r\":$3}" >>$OUT; }
: >$OUT
r=1
while [ $r -le $RUNS ]; do
  stack 16384 1
  rec culprit $r "$($B/undertow blame $PAIRS $EP $((r+100)) camera logger planner)"
  rec bound $r "$($B/undertow bound $BLOCKS 1000 $((r+200)) camera=$BUD)"
  rec ping_free $r "$($B/work ping 1 45 brake 300)"
  $B/undertow hold camera 6 & h=$!; sleep 1
  rec ping_held $r "$($B/work ping 1 45 brake 300)"; wait $h
  halt_all
  stack 1 1
  rec placebo $r "$($B/undertow blame $PAIRS $EP $((r+300)) camera logger planner)"
  halt_all
  stack 16384 2
  rec apart $r "$($B/undertow blame $PAIRS $EP $((r+400)) camera logger planner)"
  halt_all; echo "round $r of $RUNS done"
  r=$((r+1))
done
