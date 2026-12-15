# Undertow

**Your critical thread had the CPU the whole time. It was still late.**

Processes on different cores still share cache and memory. A trace shows the
critical thread at top priority and never preempted, so it cannot say who slowed
it down. Undertow finds the client responsible by running an experiment, then
limits that client without blocking critical requests. It runs as ordinary
QNX 8.0 processes, with no kernel change and no change to client code.

## What it does

All three parts use one mechanism: **holding a client's requests at the first
server they reach.**

| Part | What it does |
| --- | --- |
| **Blame** | Holds each suspect on a random schedule and measures the critical task. Reports the effect, a 95% interval and a corrected p-value. |
| **Bill** | Charges a server's memory work to the client that asked for it, through nested servers. |
| **Bound** | Holds a client that is over budget. Requests from critical clients are never held. |

## Results on QNX 8.0

Target: QNX 8.0.0 x86_64 under QEMU/KVM, 4 vCPUs, AMD EPYC 7763 host.

<!-- RESULTS -->
Pilot, one run per map size. The critical task is a 1 kHz loop that reads a map.

| | 4 MiB map (fits in L3) | 64 MiB map (does not) |
| --- | --- | --- |
| Effect of the camera (culprit) | **+35.9%** (21.4 to 52.0) | +1.8% (1.0 to 2.6) |
| Effect of the planner, busy at the same moments | -4.9% (-15.5 to 6.4) | +0.9% (0.1 to 1.7) |
| Clients blamed | camera only | camera only |
| Clients blamed in the placebo | none | none |
| Median slowdown removed by the limit | 26.2% (15.2 to 37.5) | 1.7% (0.6 to 3.1) |

At 4 MiB the limit did not measurably improve p99: 1.5% (-5.6 to 8.5).
<!-- /RESULTS -->

A server held back by a higher-priority thread still answers a critical client
in 183 µs (median), because it inherits the client's priority. With inheritance
switched off, the same request takes 5,136 µs. See
[`gate_inherit.txt`](results/qnx/gate_inherit.txt).

## Why QNX

| QNX feature | What Undertow uses it for | Where |
| --- | --- | --- |
| `MsgReceive` with `_msg_info` | The kernel states who sent each message, so clients need no change and no header | `Receiver::next` in `qnx/src/ut.hpp` |
| Delayed `MsgReply` | A held client simply stays reply-blocked, using no CPU | `Receiver::next` |
| Message priority inheritance | A critical request pulls the server past work of lower priority | `qnx/gate_inherit.c` |
| Pulses | Wake servers when a budget refills | `Waker` in `ut.hpp` |
| Runmasks, `SCHED_FIFO` | Place and order every part of the test system | `pin`, `prio` in `ut.hpp` |

Linux has memory regulators too. What QNX makes simple is the request path:
drivers and file services are separate processes reached by messages, so one
small receive wrapper sees, bills and holds all of a client's work.

## Try it

You need an x86-64 Ubuntu machine with `/dev/kvm` and a free QNX licence.

    scripts/setup_qnx.sh qnx-setup-*.run /tmp      # SDP 8.0, your own login
    scripts/build_qnx.sh /tmp/qnx800               # qcc / q++, gcc 12.2
    scripts/boot_qnx.sh /tmp/qnx800 /tmp/vm        # QEMU target
    TTY=1 scripts/on_target.sh sh ./live.sh        # watch, blame, bound on one screen
    scripts/on_target.sh sh ./experiment.sh /data/ut /data/ut/results.jsonl 1
    scripts/on_target.sh cat results.jsonl > results.jsonl
    tools/report.py results.jsonl report.html --env "your target"

The [codelab](docs/CODELAB.md) walks through each step and explains it.

Without QNX, the statistics and a Linux contention test still build:

    cmake -S . -B build && cmake --build build && ctest --test-dir build

## Use it in your own server

Replace `MsgReceive` and `MsgReply` with the wrapper, and say how many bytes
each request moves:

    ut::Shm* shm = ut::attach();
    ut::Receiver rx(shm, "camera_store");
    char msg[256]; _msg_info info;
    for (;;) {
      rcvid_t id = rx.next(msg, sizeof msg, &info);   // held clients wait here
      if (id <= 0) continue;
      rx.bill(bytes_moved);
      rx.reply(id, EOK, nullptr, 0);
    }

## Limits

- Prototype. Not safety-certified, and not evidence for certification.
- Effects are averages, not worst-case execution times.
- Servers report the bytes they move. Undertow does not yet measure them; a
  hardware-counter check exists (`qnx/gate_pmu.c`) but this target has no PMU.
- A CPU-only process is held with `SIGSTOP`.
- One receiving thread per channel. Requests over 256 bytes can be held only if
  the server reads the rest with `MsgRead`.
- Holding one client can free CPU for another on the same core. Read results
  with the placement in `scripts/experiment.sh` in mind.
- Timing comes from a virtual machine on a shared host. Compare conditions
  within a run; do not read the numbers as hardware latencies.

## Prior work

MemGuard (Yun et al., RTAS 2013) budgets memory bandwidth per core. CPI2 (Zhang
et al., EuroSys 2013) finds antagonists by correlation, then throttles them. Coz
(Curtsinger and Berger, SOSP 2015) profiles code by experiment. "Scheduling
Constraints" (RTAS 2026) adds MemGuard-style budgets inside the L4Re microkernel.
Undertow combines randomised tests with per-request billing in user space.

MIT licence. QNX is a trademark of BlackBerry Limited; this project is
independent and not endorsed by them.
