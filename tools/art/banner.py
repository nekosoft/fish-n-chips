#!/usr/bin/env python3
"""Draw docs/img/banner.svg, the animated title at the top of the README.

    python3 tools/art/banner.py

The title and tagline use the firmware's own 5x7 font
(components/display/font6x8.h) and the fish is art/fish.json in the
firmware's palette, so the banner looks like the board. Colours follow the
workshop slides. Animation is plain CSS inside the SVG (GitHub shows it in
an <img>; no scripts), plus one SMIL sweep of the title colours. The
CSS animation stops for readers who prefer reduced motion.
"""

from __future__ import annotations

import json
import re
from pathlib import Path

import compile as artc  # tools/art/compile.py: the firmware palette

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "docs" / "img" / "banner.svg"

# Workshop slide colours.
INK, PANEL, CYAN, PINK, YELLOW, VIOLET, SOFT = (
    "#0B1026", "#10163A", "#3DE8FF", "#FF4FA3", "#FFD23F", "#9B8CFF", "#BAC4EA")

W, H = 960, 270


def load_font() -> dict[str, list[int]]:
    src = (ROOT / "components" / "display" / "font6x8.h").read_text()
    rows = re.findall(r"\{((?:0x[0-9A-Fa-f]{2},\s*){4}0x[0-9A-Fa-f]{2})\}", src)
    return {chr(0x20 + i): [int(b, 16) for b in r.split(",")] for i, r in enumerate(rows)}


FONT = load_font()


def text_rects(text: str, x: int, y: int, sc: int) -> str:
    """Pixel text as runs of rects (columns are bytes, bit 0 = top row)."""
    out = []
    for n, ch in enumerate(text):
        cols = FONT.get(ch, FONT[" "])
        for row in range(7):
            c = 0
            while c < 5:
                if cols[c] >> row & 1:
                    k = c
                    while k < 5 and cols[k] >> row & 1:
                        k += 1
                    out.append(f'<rect x="{x + (n * 6 + c) * sc}" y="{y + row * sc}" '
                               f'width="{(k - c) * sc}" height="{sc}"/>')
                    c = k
                else:
                    c += 1
    return "".join(out)


def hex565(v: int) -> str:
    r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
    return "#%02X%02X%02X" % (r * 255 // 31, g * 255 // 63, b * 255 // 31)


def fish_frames(sc: int) -> list[str]:
    d = json.loads((ROOT / "art" / "fish.json").read_text())
    pal = {k: hex565(v[1]) for k, v in artc.load_colors().items()}
    frames = []
    for frame in d["frames"]:
        rects = []
        for j, row in enumerate(frame):
            i = 0
            while i < len(row):
                ch = row[i]
                if ch in d["palette"]:
                    k = i
                    while k < len(row) and row[k] == ch:
                        k += 1
                    rects.append(f'<rect x="{i * sc}" y="{j * sc}" width="{(k - i) * sc}" '
                                 f'height="{sc}" fill="{pal[d["palette"][ch]]}"/>')
                    i = k
                else:
                    i += 1
        frames.append("".join(rects))
    return frames


def build() -> str:
    title = "fish-n-chips"
    tsc = 9                                   # title pixel size
    tw = len(title) * 6 * tsc - tsc
    tx, ty = (W - tw) // 2, 58
    tag = "passive tracker + surveillance detector"
    gsc = 3
    gx, gy = (W - (len(tag) * 6 * gsc - gsc)) // 2, 142
    prompt = "> ./listen --passive"
    psc = 2
    px, py = 28, 22
    pw = len(prompt) * 6 * psc

    fsc = 3                                   # fish pixel size: 96 x 66
    f0, f1 = fish_frames(fsc)
    lane_y = 186

    bubbles = "".join(
        f'<circle class="bub" style="animation-delay:{d}s" cx="{x}" cy="{H - 8}" r="{r}"/>'
        for x, r, d in [(120, 3, 0), (300, 2, 1.7), (520, 3, 3.1), (690, 2, 0.9), (860, 3, 2.4)])

    css = f"""
.bg{{fill:{INK}}}
.scan{{fill:url(#scan)}}
.title rect{{fill:url(#grad)}}
.shadow rect{{fill:{PINK};opacity:.55}}
.tag rect{{fill:{SOFT}}}
.prompt rect{{fill:{CYAN}}}
.cur{{fill:{YELLOW};animation:blink 1s steps(1) infinite}}
.sand{{fill:{PANEL}}}
.bub{{fill:none;stroke:{CYAN};stroke-width:1.5;opacity:0;animation:rise 6s linear infinite}}
.title{{animation:glitch 7s steps(1) infinite}}
.shadow{{animation:glitch2 7s steps(1) infinite}}
.type{{animation:type 3s steps({len(prompt)}) 1 both}}
.swim{{animation:swim 16s ease-in-out infinite}}
.face{{transform-box:fill-box;transform-origin:center;animation:turn 16s steps(1) infinite}}
.bob{{animation:bob 2.4s ease-in-out infinite}}
.f1{{animation:flap .6s steps(1) infinite}}
.f0{{animation:flap .6s steps(1) -.3s infinite}}
@keyframes blink{{50%{{opacity:0}}}}
@keyframes type{{from{{width:0}}to{{width:{pw}px}}}}
@keyframes rise{{0%{{opacity:0;transform:translateY(0)}}10%{{opacity:.7}}100%{{opacity:0;transform:translateY(-110px)}}}}
@keyframes glitch{{0%,100%{{transform:none}}92%{{transform:translate(-4px,0)}}93%{{transform:translate(5px,-2px)}}94%{{transform:none}}}}
@keyframes glitch2{{0%,100%{{transform:translate(5px,5px)}}92%{{transform:translate(12px,3px)}}93%{{transform:translate(-3px,7px)}}94%{{transform:translate(5px,5px)}}}}
@keyframes swim{{0%{{transform:translateX(40px)}}46%{{transform:translateX({W - 140}px)}}50%{{transform:translateX({W - 140}px)}}96%{{transform:translateX(40px)}}100%{{transform:translateX(40px)}}}}
@keyframes turn{{0%{{transform:scaleX(1)}}48%{{transform:scaleX(-1)}}98%{{transform:scaleX(1)}}}}
@keyframes bob{{50%{{transform:translateY(8px)}}}}
@keyframes flap{{50%{{opacity:0}}}}
@media (prefers-reduced-motion:reduce){{*{{animation:none!important}}.type{{width:{pw}px}}}}
"""
    return f"""<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" width="{W}" height="{H}" shape-rendering="crispEdges" role="img" aria-label="fish-n-chips: passive tracker and surveillance detector. A pixel-art fish swims below the title.">
<!-- Generated by tools/art/banner.py; do not edit. -->
<defs>
<linearGradient id="grad" gradientUnits="userSpaceOnUse" x1="{tx}" x2="{tx + tw}" y1="0" y2="0" spreadMethod="reflect">
<stop offset="0" stop-color="{CYAN}"/><stop offset=".5" stop-color="{VIOLET}"/><stop offset="1" stop-color="{PINK}"/>
<animate class="sweep" attributeName="x1" values="{tx};{tx + tw};{tx}" dur="8s" repeatCount="indefinite"/>
<animate class="sweep" attributeName="x2" values="{tx + tw};{tx + 2 * tw};{tx + tw}" dur="8s" repeatCount="indefinite"/>
</linearGradient>
<pattern id="scan" width="4" height="4" patternUnits="userSpaceOnUse"><rect width="4" height="1" fill="#ffffff" opacity=".035"/></pattern>
<clipPath id="typed"><rect class="type" x="{px}" y="{py - 2}" height="{7 * psc + 4}" width="{pw}"/></clipPath>
</defs>
<style>{css}</style>
<rect class="bg" width="{W}" height="{H}" rx="14"/>
<g class="prompt" clip-path="url(#typed)">{text_rects(prompt, px, py, psc)}</g>
<rect class="cur" x="{px + pw + 4}" y="{py}" width="{5 * psc}" height="{7 * psc}"/>
<g class="shadow">{text_rects(title, tx, ty, tsc)}</g>
<g class="title">{text_rects(title, tx, ty, tsc)}</g>
<g class="tag">{text_rects(tag, gx, gy, gsc)}</g>
<rect class="sand" y="{H - 16}" width="{W}" height="16"/>
{bubbles}
<g class="swim"><g transform="translate(0 {lane_y})"><g class="bob"><g class="face">
<g class="f0">{f0}</g><g class="f1">{f1}</g>
</g></g></g></g>
<rect class="scan" width="{W}" height="{H}" rx="14"/>
</svg>
"""


def main() -> None:
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(build(), encoding="utf-8")
    print(f"[art] wrote {OUT.relative_to(ROOT)} ({OUT.stat().st_size // 1024} KiB)")


if __name__ == "__main__":
    main()
