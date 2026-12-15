#!/bin/bash
# Builds everything for QNX 8.0 x86-64. usage: build_qnx.sh [SDP_DIR]
set -e
cd "$(dirname "$0")/.."; source "${1:-/tmp/qnx800}/qnxsdp-env.sh" >/dev/null
mkdir -p build-qnx
for f in gate_inherit gate_pmu; do qcc -Vgcc_ntox86_64 -O2 -Wall -D_QNX_SOURCE qnx/$f.c -o build-qnx/$f; done
for f in work undertow; do q++ -Vgcc_ntox86_64 -std=gnu++17 -O2 -Wall -D_QNX_SOURCE -Iinclude qnx/src/$f.cpp -o build-qnx/$f; done
file build-qnx/*
