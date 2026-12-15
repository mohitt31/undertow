#!/usr/bin/env python3
"""Build docs/index.html: a browser replay of a recorded `undertow live` session.
usage: build_demo.py SESSION.out SESSION.time RESULTS.jsonl docs/index.html
Needs pyte. Every number on the page comes from the three input files."""
import html, json, sys, pyte, pathlib
out, tim, res, dst = sys.argv[1:5]
raw = open(out, "rb").read(); raw = raw[raw.index(b"\n") + 1:]
ev, t, p = [], 0.0, 0
for l in open(tim):
    f = l.split()
    if f[0] in "IHS": t += float(f[1]); continue
    d, n = (f[1], f[2]) if f[0] == "O" else f[:2]
    t += float(d); ev.append((t, raw[p:p + int(n)])); p += int(n)
sc = pyte.Screen(110, 26); st = pyte.ByteStream(sc)
def line(r):
    s, cur, buf = "", None, ""
    for c in range(110):
        g = sc.buffer[r][c]; k = (g.fg, g.bg, g.bold)
        if k != cur:
            if buf: s += span(cur, buf)
            cur, buf = k, ""
        buf += g.data
    return s + span(cur, buf.rstrip() if cur[1] == "default" else buf)
def span(k, b):
    b = html.escape(b); fg, bg, bold = k
    css = (f"color:#{fg};" if len(fg) == 6 else "") + (f"background:#{bg};" if len(bg) == 6 else "") + ("font-weight:700" if bold else "")
    return f'<span style="{css}">{b}</span>' if css and b.strip() or bg != "default" else b
lines, frames, marks = {}, [], {}
for i, (t, b) in enumerate(ev):
    st.feed(b); txt = "\n".join(sc.display)
    if "UNDERTOW" not in txt or (i + 1 < len(ev) and ev[i + 1][0] - t < .03): continue
    for k, m in (("blame", "test 1 of"), ("verdict", "BLAMED"), ("bound", "without the limit")):
        if m in txt: marks.setdefault(k, round(t, 2))
    frames.append([round(t, 2)] + [lines.setdefault(line(r), len(lines)) for r in range(24)])
t0 = frames[0][0]
for f in frames: f[0] = round(f[0] - t0, 2)
marks = {k: round(v - t0, 2) for k, v in marks.items()}
R = [json.loads(l) for l in open(res)]
blame = {k: {} for k in ("culprit", "apart", "placebo")}
for r in R:
    for s in r["r"].get("suspects", []):
        blame[r["scenario"]].setdefault(s["name"], []).append([round(s["effect_pct"], 1), round(s["lo"], 1), round(s["hi"], 1), s["guilty"]])
bound = [[b["off"]["mean"], b["on"]["mean"]] + [round(b[k][0], 1) for k in ("slowdown_removed_mean_pct", "slowdown_removed_p99_pct")] for r in R if r["scenario"] == "bound" for b in [r["r"]]]
D = json.dumps(dict(lines=list(lines), frames=frames, marks=marks, blame=blame, bound=bound), ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
tpl = pathlib.Path(__file__).with_name("demo.html").read_text()
open(dst, "w").write(tpl.replace("/*DATA*/null", D)); print(dst, len(D) // 1024, "KiB", marks, len(frames), "frames")
