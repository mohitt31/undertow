#!/usr/bin/env python3
"""Turn results.jsonl from scripts/experiment.sh into one self-contained HTML page.
usage: report.py results.jsonl report.html [--env "target description"]
Standard library only. SPDX-License-Identifier: MIT"""
import argparse, html, json, statistics as st

CSS = """:root{color-scheme:light;--bg:#fff;--fg:#191919;--mut:#666;--line:#e3e3e3;--zero:#8a8a8a;--a:#257de0;--b:#f47230;--bad:#dc3c3d}
@media(prefers-color-scheme:dark){:root{color-scheme:dark;--bg:#191919;--fg:#efefef;--mut:#9c9c9c;--line:#333;--zero:#8a8a8a;--a:#338ced;--b:#e76624;--bad:#eb6263}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:16px/1.55 system-ui,sans-serif}main{max-width:860px;margin:auto;padding:40px 20px 64px}
h1{font-size:30px;line-height:1.2;margin:0 0 8px}h2{font-size:20px;margin:44px 0 6px}p{max-width:68ch;margin:6px 0 14px}.mut{color:var(--mut);font-size:14px}
svg{width:100%;height:auto;display:block}text{fill:var(--fg);font:13px system-ui,sans-serif}.t{fill:var(--mut);font-size:12px}
table{border-collapse:collapse;width:100%;font-size:14px;font-variant-numeric:tabular-nums}th,td{text-align:right;padding:6px 8px;border-bottom:1px solid var(--line)}th:first-child,td:first-child{text-align:left}th{color:var(--mut);font-weight:500}
.wrap{overflow-x:auto}details{margin-top:12px}summary{cursor:pointer;color:var(--mut);font-size:14px}.hit:hover{stroke-width:5}"""

def forest(rows, title):
    """rows: (label, [(effect, lo, hi, guilty)])"""
    vals = [v for _, pts in rows for p in pts for v in p[:3]] + [0]
    lo, hi = min(vals), max(vals); pad = (hi - lo) * .08 or 1; lo -= pad; hi += pad
    L, W, step, gap = 150, 820, 13, 20
    x = lambda v: L + (v - lo) / (hi - lo) * (W - L - 20)
    y, body = 14, []
    for label, pts in rows:
        mid = y + step * (len(pts) - 1) / 2
        n = sum(p[3] for p in pts)
        body.append(f'<text x="0" y="{mid:.0f}">{html.escape(label)}</text><text class="t" x="0" y="{mid+16:.0f}">blamed {n} of {len(pts)}</text>')
        for e, a, b, g in pts:
            c = "var(--bad)" if g else "var(--a)"
            tip = f"{label}: {e:+.2f}% (95% CI {a:+.2f} to {b:+.2f}), {'blamed' if g else 'not blamed'}"
            mark = f'<rect x="{x(e)-4:.1f}" y="{y-4}" width="8" height="8" fill="{c}"/>' if g else f'<circle cx="{x(e):.1f}" cy="{y}" r="4" fill="{c}"/>'
            body.append(f'<g><title>{html.escape(tip)}</title><line class="hit" x1="{x(a):.1f}" x2="{x(b):.1f}" y1="{y}" y2="{y}" stroke="{c}" stroke-width="2"/>{mark}</g>')
            y += step
        y += gap
    span = hi - lo; s = next(k for k in (.1, .2, .5, 1, 2, 5, 10, 20, 50, 100, 1000) if span / k <= 8)
    t = int(lo / s) - 1; ax = []
    while t * s <= hi:
        if t * s >= lo: ax.append(f'<line x1="{x(t*s):.1f}" x2="{x(t*s):.1f}" y1="4" y2="{y-8}" stroke="{"var(--zero)" if t==0 else "var(--line)"}"/><text class="t" text-anchor="middle" x="{x(t*s):.1f}" y="{y+8}">{t*s:+g}%</text>' if t else f'<line x1="{x(0):.1f}" x2="{x(0):.1f}" y1="4" y2="{y-8}" stroke="var(--zero)"/><text class="t" text-anchor="middle" x="{x(0):.1f}" y="{y+8}">0</text>')
        t += 1
    return f'<svg role="img" aria-label="{html.escape(title)}" viewBox="0 0 {W} {y+16}">{"".join(ax)}{"".join(body)}</svg>'

def table(head, rows):
    h = "".join(f"<th>{html.escape(c)}</th>" for c in head)
    return f'<div class="wrap"><table><tr>{h}</tr>' + "".join("<tr>" + "".join(f"<td>{html.escape(str(c))}</td>" for c in r) + "</tr>" for r in rows) + "</table></div>"

def blame_rows(recs):
    names = [s["name"] for s in recs[0]["r"]["suspects"]]
    return [(n, [(s["effect_pct"], s["lo"], s["hi"], s["guilty"]) for r in recs for s in r["r"]["suspects"] if s["name"] == n]) for n in names]

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("src"); ap.add_argument("dst"); ap.add_argument("--env", default="not stated"); a = ap.parse_args()
    recs = [json.loads(l) for l in open(a.src) if l.strip()]
    g = {k: [r for r in recs if r["scenario"] == k] for k in ("culprit", "placebo", "bound")}
    if not g["culprit"]: raise SystemExit("no culprit runs in " + a.src)
    out = [f"<h1>Who slowed the critical task?</h1><p class=mut>Undertow report. Target: {html.escape(a.env)}. {len(recs)} experiments.</p>"]
    maps = sorted({r.get("map_mib", 64) for r in recs})
    at = lambda k, m: [r for r in g[k] if r.get("map_mib", 64) == m]
    out.append("<p>Each line below is one randomised experiment: how much longer the critical task's median run takes when that client is free to run. Lines that cross zero show no detectable effect. Red squares were blamed after correcting for testing several clients.</p>")
    for m in maps:
        if at("culprit", m): out.append(f"<h2>Blame, critical task reads a {m} MiB map</h2>" + forest(blame_rows(at("culprit", m)), f"Effect of each client, {m} MiB map"))
        if at("placebo", m): out.append(f"<h2>Placebo, {m} MiB map</h2><p>Same clients, but the camera copies almost nothing. Nobody should be blamed.</p>" + forest(blame_rows(at("placebo", m)), f"Placebo, {m} MiB map"))
    if g["bound"]:
        out.append("<h2>Bound: limit the client that was blamed</h2><p>The limit was switched on and off in random order within pairs of blocks. An interval that includes zero shows no proven benefit.</p>" + table(
            ["Map", "Run", "p50 off", "p50 on", "Slowdown removed, p50 (95% CI)", "p99 off", "p99 on", "Slowdown removed, p99 (95% CI)", "MiB/s off", "on"],
            [[f'{r.get("map_mib", 64)} MiB', r["run"], f'{b["off"]["p50"]:.1f} µs', f'{b["on"]["p50"]:.1f} µs', "{:+.1f}% ({:+.1f} to {:+.1f})".format(*b["slowdown_removed_p50_pct"]), f'{b["off"]["p99"]:.1f} µs', f'{b["on"]["p99"]:.1f} µs', "{:+.1f}% ({:+.1f} to {:+.1f})".format(*b["slowdown_removed_p99_pct"]), f'{b["off"]["mib_s"]:.0f}', f'{b["on"]["mib_s"]:.0f}'] for m in maps for r in at("bound", m) for b in [r["r"]]]))
    pings = [r for k in ("ping_free", "ping_held") for r in recs if r["scenario"] == k]
    if pings:
        out.append("<h2>Critical request through the shared server</h2><p>Reply time of a small high-priority request while the camera runs freely, and while it is held.</p>" + table(["Camera", "Map", "Run", "p50", "p99", "max"], [["free" if r["scenario"] == "ping_free" else "held", f'{r.get("map_mib", 64)} MiB', r["run"]] + [f'{r["r"][k]/1000:.2f} ms' for k in ("p50", "p99", "max")] for r in pings]))
    allb = [[r["scenario"], f'{r.get("map_mib", 64)} MiB', r["run"], s["name"], f'{s["effect_pct"]:+.2f}', f'{s["lo"]:+.2f} to {s["hi"]:+.2f}', f'{s["p_holm"]:.4f}', "yes" if s["guilty"] else "no", f'{s["mib_s"]:.0f}'] for k in ("culprit", "placebo") for r in g[k] for s in r["r"]["suspects"]]
    out.append("<details><summary>All blame results as a table</summary>" + table(["Scenario", "Map", "Run", "Client", "Effect %", "95% CI", "Adjusted p", "Blamed", "MiB/s billed"], allb) + "</details>")
    out.append("<h2>How to read this</h2><p>Effects are averages over the experiment, not worst-case execution times. They hold for this target, workload and placement. A client that is not blamed may still have an effect too small for this many epochs to detect.</p>")
    open(a.dst, "w").write(f'<!DOCTYPE html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Undertow report</title><style>{CSS}</style><main>{"".join(out)}</main></html>')

if __name__ == "__main__": main()
