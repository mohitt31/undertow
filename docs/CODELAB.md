# Codelab: find and stop a noisy neighbour on QNX 8.0

**No QNX machine at hand?** Replay the same session in your
[browser](https://mohitt31.github.io/undertow/) first.

Two processes are busy at the same moments. One of them slows your critical
task through the shared cache. You will find out which one by experiment, then
limit it without blocking a critical request.

**You need:** an x86-64 Ubuntu 22.04 or 24.04 machine with KVM and 4 or more
CPUs, about 10 GB of free disk, and a free
[QNX non-commercial licence](https://www.qnx.com/getqnx). No board is needed.

**Time:** about 30 minutes plus the SDP download.

## 1. Check the host

    ls -l /dev/kvm
    lscpu -e

`/dev/kvm` must exist. Pure emulation will run the code, but it cannot show
real cache contention. In `lscpu -e`, CPUs with the same CORE number share one
physical core. This codelab assumes pairs (0,1) and (2,3).

## 2. Install SDP 8.0

Download *QNX Software Center, Linux Hosts* from your myQNX account, then:

    scripts/setup_qnx.sh ~/Downloads/qnx-setup-*.run /tmp

You type your own login. If a package download times out, run it again: finished
downloads are cached.

## 3. Build and boot

    scripts/build_qnx.sh /tmp/qnx800
    scripts/boot_qnx.sh /tmp/qnx800 /tmp/vm

Expected: a `uname -a` line that starts with `QNX` and contains `8.0.0`.

## 4. See priority inheritance beat a busy core

    scripts/on_target.sh ./gate_inherit

A server sits on CPU 1 at priority 10. A plug thread at priority 20 occupies
that CPU in 5 ms bursts. A client at priority 50 sends the server a message at
the start of a burst. One run on our target printed:

    inheritance on         median    183.2 us ...
    fixed priority         median   5136.4 us ...

With inheritance on, the server takes the client's priority and passes the
plug. With `_NTO_CHF_FIXED_PRIORITY` it waits for the whole burst.

**Try it:** raise the plug above 50 in `qnx/gate_inherit.c`. What happens to
the first line, and why?

## 5. Blame

See the whole idea on one screen first (about a minute, terminal at least 110
columns by 26 rows):

    TTY=1 scripts/on_target.sh sh ./live.sh

Then run the full test, which saves its results:

    scripts/on_target.sh sh ./experiment.sh /data/ut /data/ut/results.jsonl 1

The script starts a 1 kHz control loop and three clients:

| Client | What it does |
| --- | --- |
| camera | asks `store` for 16 MiB copies, which `store` passes to `blk` |
| logger | asks for 16 KiB copies |
| planner | uses CPU only, at exactly the same moments as the camera |

Watching load cannot separate the camera from the planner, because they are
busy together. `undertow blame` holds each client on a random schedule and
measures the control loop. Each pair of epochs uses opposite choices, so slow
drift cancels out.

Look for `"guilty":true`. Then look at the `placebo` line, where the camera
copies almost nothing. Ideally nobody is blamed there. In our eight rounds the
camera was still blamed twice, at +6% and +7%, so read the size of an effect and
not only the verdict. The `apart` line moves the driver to another core.

One round on our target printed, shortened:

    "name":"camera","effect_pct":44.3,"lo":39.9,"hi":49.4,"guilty":true
    "name":"logger","effect_pct":3.2,"lo":0.2,"hi":6.7,"guilty":false
    "name":"planner","effect_pct":-4.2,"lo":-7.2,"hi":-0.7,"guilty":false

## 6. Read the bill

    scripts/on_target.sh ./undertow top 2

(Run this while the experiment is running.) The copying happens inside `blk`,
which never talks to the camera. The traffic is still billed to the camera:
`blk` sees that its caller is a `store` thread, and looks up whose request that
thread is handling. The client and the message format are unchanged.

## 7. Bound

The `bound` line switches the camera's budget on and off in random order.
Compare `mean` for `off` and `on`, and read the interval in
`slowdown_removed_mean_pct`. If it includes zero, you have not shown a benefit.

## 8. Make the report

    scripts/on_target.sh cat results.jsonl > results.jsonl
    tools/report.py results.jsonl report.html --env "your target"

## Troubleshooting

| Symptom | Fix |
| --- | --- |
| `Cannot find anything in local repository` | The mirror step did not run. Run the setup script again. |
| `License key is not activated` | `qnxsoftwarecenter_clt -addLicenseKey KEY` |
| mkqnximage stops about an empty directory | Add `--force` |
| Host forwarding error from QEMU | Another program uses port 2299 |
| `syntax error: '(' unexpected` | A function name collides with a QNX shell alias, for example `stop` |
| `victim is not reporting` | The victim is not running, or another thread at higher priority shares CPU 0 |

## Exercises

1. Change the size of the critical task's table in `stack` (`0.25` is 256 KiB).
   Where does the camera's effect grow or fade, and how does that compare with
   your L2 cache size?
2. Put the planner on CPU 1, the victim's SMT sibling. Is it still innocent?
3. Add a fourth client and check the placebo again.
