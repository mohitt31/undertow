#!/usr/bin/env python3
"""Turn a recorded terminal session into an MP4, at its original speed.

Record:  script -q --log-out live.out --log-timing live.time -c "COMMAND"
Render:  render_session.py live.out live.time out.mp4 [--cols 110 --rows 30 --fps 10 --still SECONDS]
Needs pyte, Pillow and ffmpeg. Nothing is drawn that the session did not print.
"""
import argparse, subprocess, pyte
from PIL import Image, ImageDraw, ImageFont
a = argparse.ArgumentParser(); a.add_argument("out"); a.add_argument("timing"); a.add_argument("mp4")
a.add_argument("--cols", type=int, default=110); a.add_argument("--rows", type=int, default=30)
a.add_argument("--fps", type=int, default=10); a.add_argument("--still", type=float)
a.add_argument("--font", default="/usr/share/fonts/truetype/dejavu/DejaVuSansMono"); o = a.parse_args()
raw = open(o.out, "rb").read()
raw = raw[raw.index(b"\n") + 1:] if raw.startswith(b"Script started") else raw
ev, t, p = [], 0.0, 0
for line in open(o.timing):
    f = line.split()
    if f[0] in "IHS": t += float(f[1]); continue
    d, n = (f[1], f[2]) if f[0] == "O" else f[:2]
    t += float(d); ev.append((t, raw[p:p + int(n)])); p += int(n)
W, H = 1920, 1080; size = 28
F = [ImageFont.truetype(o.font + s + ".ttf", size) for s in ("", "-Bold")]
cw, ch = F[0].getlength("M"), 34; x0, y0 = (W - cw * o.cols) / 2, (H - ch * o.rows) / 2
BG, FG = (14, 17, 22), (222, 226, 232)
def rgb(c, d): return d if c == "default" else tuple(int(c[i:i + 2], 16) for i in (0, 2, 4)) if len(c) == 6 else d
screen = pyte.Screen(o.cols, o.rows); stream = pyte.ByteStream(screen)
def frame():
    im = Image.new("RGB", (W, H), BG); d = ImageDraw.Draw(im)
    for r in range(o.rows):
        row = screen.buffer[r]
        for c in range(o.cols):
            g = row[c]; x, y = x0 + c * cw, y0 + r * ch
            if g.bg != "default": d.rectangle([x, y, x + cw, y + ch], fill=rgb(g.bg, BG))
            k = " ▁▂▃▄▅▆▇█".find(g.data) if g.data else 0
            if k > 0: d.rectangle([x + 1, y + ch * (1 - k / 8), x + cw - 1, y + ch], fill=rgb(g.fg, FG))
            elif g.data.strip(): d.text((x, y), g.data, font=F[g.bold], fill=rgb(g.fg, FG))
    return im
if o.still is not None:
    for s, b in ev:
        if s <= o.still: stream.feed(b)
    frame().save(o.mp4); raise SystemExit
ff = subprocess.Popen(["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(o.fps), "-i", "-", "-c:v", "libx264", "-crf", "16", "-pix_fmt", "yuv420p", "-r", "30", o.mp4], stdin=subprocess.PIPE)
i, last = 0, None
for n in range(int((ev[-1][0] + 2) * o.fps)):
    new = False
    while i < len(ev) and ev[i][0] <= n / o.fps: stream.feed(ev[i][1]); i += 1; new = True
    if new or last is None: last = frame().tobytes()
    ff.stdin.write(last)
ff.stdin.close(); ff.wait()
