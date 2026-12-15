#!/bin/sh
# Runs on the QNX target. Starts the demo system and opens the live screen.
# Same workload as experiment.sh. usage: live.sh [BIN_DIR] [PAIRS] [BUDGET_MIB_S] [SEED]
B=${1:-/data/ut}; PIDS=""
launch() { $B/work "$@" & PIDS="$PIDS $!"; }
halt_all() { for p in $PIDS; do kill -CONT $p; kill -KILL $p; done 2>/dev/null; PIDS=""; }
trap halt_all EXIT INT TERM
$B/undertow init >/dev/null
launch victim 0 50 0.25 16384; launch blk 1 20; sleep 1; launch store 3 20; sleep 1
launch client 3 10 camera 16384 4000 7
launch client 3 10 logger 16 10000 11
launch spin 3 9 planner 300 4000 7
sleep 2
$B/undertow live ${2:-60} 200 ${4:-2026} ${3:-50} camera logger planner
