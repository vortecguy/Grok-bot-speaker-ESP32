#!/usr/bin/env python3
"""Draws the guide's diagrams into docs/img: the status light's states and the button layout.

The colours and brightness come from src/Light.cpp (ORANGE {1, .35, 0}, RED, GREEN {0, 1, .1}, BLUE {0, .25, 1}).
These are diagrams, not photographs: the light is drawn as a ring of 7 dots whatever the board's real layout.
Run from the repository root: python3 tools/docs/make_images.py
"""
import math
import pathlib

OUT = pathlib.Path("docs/img")
ORANGE, RED, GREEN, BLUE = (1, .35, 0), (1, 0, 0), (0, 1, .1), (0, .25, 1)

# name, title, caption, colour, brightness of the lit frame, blinking or pulsing
STATES = [
    ("idle", "Off", "Waiting for “Hey Grok”", ORANGE, 0, ""),
    ("listening", "Orange", "Listening: brighter as you speak", ORANGE, .8, ""),
    ("thinking", "Orange, pulsing", "Working out the answer", ORANGE, .55, "pulse"),
    ("speaking", "Orange", "Answering: follows the voice", ORANGE, 1, ""),
    ("muted", "Red", "Microphone muted", RED, .45, ""),
    ("alert", "Orange, flashing", "Timer, reminder or announcement", ORANGE, 1, "blink"),
    ("dropin", "Green", "Drop-in call open", GREEN, .7, ""),
    ("setup", "Blue, blinking", "Setup hotspot open", BLUE, .8, "blink"),
    ("error", "Red, blinking", "No WiFi, no key, or can't reach Grok", RED, .8, "blink"),
]


def hexcol(c, k):
    # Brightness on a dark board: mix toward the colour from a dark gray, gamma-ish so dim still reads.
    base = 0x26
    return "#" + "".join(f"{int(base + (255 * min(1, ch * (k ** .6) * 1.0) - base) * (k ** .6) if k else base):02x}"
                         for ch in c)


def ring(cx, cy, r, colour, k, anim, uid):
    lit = hexcol(colour, k)
    parts = []
    if k:
        parts.append(f'<circle cx="{cx}" cy="{cy}" r="{r * 1.9:.1f}" fill="url(#glow{uid})"/>')
    pts = [(cx, cy)] + [(cx + r * math.cos(a), cy + r * math.sin(a))
                        for a in (math.pi / 2 + i * math.pi / 3 for i in range(6))]
    for x, y in pts:
        parts.append(f'<circle cx="{x:.1f}" cy="{y:.1f}" r="{r * .3:.1f}" fill="{lit}" stroke="#000" stroke-opacity=".4"/>')
    g = "".join(parts)
    if anim == "blink":
        g = (f'<g>{g}<animate attributeName="opacity" values="1;1;.08;.08" keyTimes="0;.5;.5;1" '
             f'dur="{1 if colour != ORANGE else .5}s" repeatCount="indefinite"/></g>')
    elif anim == "pulse":
        g = f'<g>{g}<animate attributeName="opacity" values=".35;1;.35" dur="2s" repeatCount="indefinite"/></g>'
    grad = (f'<radialGradient id="glow{uid}"><stop offset="0" stop-color="{lit}" stop-opacity=".55"/>'
            f'<stop offset="1" stop-color="{lit}" stop-opacity="0"/></radialGradient>')
    return grad, g


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;")


def light_states():
    cols, cw, ch = 3, 250, 210
    w, h = cols * cw, math.ceil(len(STATES) / cols) * ch
    defs, body = [], []
    for i, (name, title, cap, colour, k, anim) in enumerate(STATES):
        x0, y0 = (i % cols) * cw, (i // cols) * ch
        d, g = ring(x0 + cw / 2, y0 + 78, 34, colour, k, anim, i)
        defs.append(d)
        body.append(f'<rect x="{x0 + 8}" y="{y0 + 8}" width="{cw - 16}" height="{ch - 16}" rx="16" fill="#121212"/>')
        body.append(g)
        body.append(f'<text x="{x0 + cw / 2}" y="{y0 + 152}" class="t">{esc(title)}</text>')
        body.append(f'<text x="{x0 + cw / 2}" y="{y0 + 176}" class="c">{esc(cap)}</text>')
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" width="{w}" height="{h}" role="img" '
           f'aria-label="The status light\'s nine states">'
           '<style>text{font-family:Inter,system-ui,-apple-system,Segoe UI,sans-serif;text-anchor:middle}'
           '.t{font-size:17px;font-weight:600;fill:#fff}.c{font-size:13.5px;fill:#b5b5b5}</style>'
           f'<defs>{"".join(defs)}</defs><rect width="{w}" height="{h}" fill="#0a0a0a"/>{"".join(body)}</svg>')
    (OUT / "light_states.svg").write_text(svg)
    # One still per state, for the flyer's front and the README.
    for i, (name, _, _, colour, k, anim) in enumerate(STATES):
        d, g = ring(60, 60, 30, colour, k, "", 0)
        (OUT / f"light_{name}.svg").write_text(
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 120 120" width="120" height="120">'
            f'<defs>{d}</defs><rect width="120" height="120" rx="20" fill="#121212"/>{g}</svg>')


def buttons():
    # Five keys along one edge, counted from the USB power end, which is on the right: key 1 next to it, key 5 at
    # the far left.
    keys = [("RESET", "Restart", "#6b6b6b"), ("BOOT", "Talk", "#ee723a"), ("K3", "Talk", "#ee723a"),
            ("K2", "Volume up", "#d9d9d9"), ("K1", "Volume down", "#d9d9d9")]
    w, h = 760, 330
    x0, gap, y = w - 150, 120, 120  # key 1, nearest the USB port
    p = ['<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d" role="img" '
         'aria-label="The five buttons from the USB power end (right): RESET, BOOT, K3, K2, K1">' % (w, h, w, h),
         '<style>text{font-family:Inter,system-ui,-apple-system,Segoe UI,sans-serif;text-anchor:middle}'
         '.k{font-size:15px;font-weight:600;fill:#cfcfcf}.a{font-size:17px;font-weight:700}'
         '.n{font-size:13px;fill:#8a8a8a}</style>',
         f'<rect width="{w}" height="{h}" fill="#0a0a0a"/>',
         # board edge
         f'<rect x="30" y="70" width="{w - 70}" height="130" rx="14" fill="#16241b" stroke="#2c4a36" stroke-width="2"/>',
         # the USB power end, on the right
         f'<rect x="{w - 52}" y="112" width="30" height="46" rx="8" fill="#9a9a9a"/>',
         f'<text x="{w - 37}" y="236" class="n">USB</text><text x="{w - 37}" y="254" class="n">power</text>']
    for i, (name, act, col) in enumerate(keys):
        cx = x0 - i * gap
        p.append(f'<rect x="{cx - 26}" y="{y - 6}" width="52" height="52" rx="8" fill="#2a2a2a" stroke="#555"/>')
        p.append(f'<circle cx="{cx}" cy="{y + 20}" r="15" fill="{col}"/>')
        p.append(f'<text x="{cx}" y="{y - 20}" class="k">{i + 1} · {name}</text>')
        p.append(f'<text x="{cx}" y="{y + 118}" class="a" fill="{col}">{act}</text>')
    p.append(f'<text x="{x0 - 2 * gap}" y="{h - 26}" class="n">Counted from the USB power end. '
             'Diagram only: not to scale.</text></svg>')
    (OUT / "buttons.svg").write_text("".join(p))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    light_states()
    buttons()
    print("wrote", ", ".join(sorted(f.name for f in OUT.glob("*.svg"))))
