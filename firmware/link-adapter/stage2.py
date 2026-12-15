"""Draws stage2.svg: the small breadboard with the 74AHCT125N for stage 2 (BUILD.md section 6). Run: python3 stage2.py"""
import os

P = 22
COLX = {"a": 0, "b": 1, "c": 2, "d": 3, "e": 4, "f": 7, "g": 8, "h": 9, "i": 10, "j": 11}
BX, BY = 400, 90
NEW = "#d81b60"
o = []


def x(c):
    return BX + COLX[c] * P


def y(r):
    return BY + (r - 1) * P


def h(n):
    return x(n[0]), y(int(n[1:]))


RAIL = {"-L": BX - 2.4 * P, "+L": BX - 1.4 * P, "-R": x("j") + 1.4 * P, "+R": x("j") + 2.4 * P}


def t(xx, yy, s, size=12, anchor="middle", weight="normal", fill="#1d1d1d"):
    o.append(f'<text x="{xx}" y="{yy}" font-size="{size}" text-anchor="{anchor}" font-weight="{weight}" fill="{fill}">{s}</text>')


def wire(pts, col, w=3.2):
    d = "M " + " L ".join(f"{a} {b}" for a, b in pts)
    o.append(f'<path d="{d}" stroke="{col}" stroke-width="{w}" fill="none" stroke-linejoin="round" stroke-linecap="round"/>')
    for a, b in (pts[0], pts[-1]):
        o.append(f'<circle cx="{a}" cy="{b}" r="4" fill="{col}" stroke="#222"/>')


def res(p1, p2, bands):
    (x1, y1), (x2, y2) = p1, p2
    o.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="#888" stroke-width="2.4"/>')
    mx, my = (x1 + x2) / 2, (y1 + y2) / 2
    if abs(y2 - y1) > abs(x2 - x1):
        o.append(f'<rect x="{mx - 6}" y="{my - 16}" width="12" height="32" rx="4" fill="#e9d7b0" stroke="#8a6d1f"/>')
        for i, c in enumerate(bands):
            o.append(f'<rect x="{mx - 6}" y="{my - 11 + i * 7}" width="12" height="3.5" fill="{c}"/>')
    else:
        o.append(f'<rect x="{mx - 16}" y="{my - 6}" width="32" height="12" rx="4" fill="#e9d7b0" stroke="#8a6d1f"/>')
        for i, c in enumerate(bands):
            o.append(f'<rect x="{mx - 11 + i * 7}" y="{my - 6}" width="3.5" height="12" fill="{c}"/>')


ROWS = 22
top, bot = y(1) - 1.6 * P, y(ROWS) + 1.7 * P
o.append(f'<rect x="{RAIL["-L"] - 0.9 * P}" y="{top}" width="{RAIL["+R"] - RAIL["-L"] + 1.8 * P}" height="{bot - top}" rx="8" fill="#f7f5ee" stroke="#b8b1a0"/>')
for r, lab, col in (("-L", "−", "#1f6fd1"), ("+L", "+", "#d32f2f"), ("-R", "−", "#1f6fd1"), ("+R", "+", "#d32f2f")):
    xx = RAIL[r]
    o.append(f'<line x1="{xx}" y1="{top + 0.9 * P}" x2="{xx}" y2="{bot - 0.3 * P}" stroke="{col}" stroke-width="2" stroke-dasharray="3 3"/>')
    t(xx, top + 0.55 * P, lab, 15, weight="bold", fill=col)
for r in range(1, ROWS + 1):
    for c in COLX:
        o.append(f'<rect x="{x(c) - 3}" y="{y(r) - 3}" width="6" height="6" fill="#bdb7a8"/>')
    t(RAIL["+R"] + 1.3 * P, y(r) + 4, str(r), 10, fill="#888")
for c in COLX:
    t(x(c), top + 1.25 * P, c, 10.5, fill="#888")
# chip, notch up
x0, x1 = x("e") - 0.5 * P, x("f") + 0.5 * P
y0, y1 = y(1) - 0.55 * P, y(7) + 0.55 * P
o.append(f'<rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{y1 - y0}" rx="3" fill="#2b2b2b"/>')
o.append(f'<path d="M {(x0 + x1) / 2 - 9} {y0} A 9 9 0 0 0 {(x0 + x1) / 2 + 9} {y0}" fill="#f7f5ee" stroke="#000"/>')
L = ["1OE", "1A", "1Y", "2OE", "2A", "2Y", "GND"]
R = ["VCC", "4OE", "4A", "4Y", "3OE", "3A", "3Y"]
for i in range(7):
    for c, lab, num, left in (("e", L[i], i + 1, True), ("f", R[i], 14 - i, False)):
        xx, yy = h(f"{c}{i + 1}")
        o.append(f'<rect x="{xx - 4}" y="{yy - 4}" width="8" height="8" fill="#c0c0c0" stroke="#555"/>')
        t(xx + (8 if left else -8), yy + 4, str(num), 9, "start" if left else "end", weight="bold", fill="#fff")
t((x0 + x1) / 2, y1 + 16, "74AHCT125N, notch UP", 10.5, weight="bold")
# rails: + and - to the outer rails
for n, rl in (("a1", "-L"), ("a5", "-L"), ("a7", "-L"), ("a4", "+L"), ("j1", "+R"), ("j2", "+R"), ("j5", "+R"), ("j3", "-R"), ("j6", "-R")):
    xx, yy = h(n)
    wire([(xx, yy), (RAIL[rl], yy)], "#d32f2f" if rl[0] == "+" else "#222", 3.0)
# 100 nF i1 -> -R (bent below)
xx, yy = h("i1")
o.append(f'<path d="M {xx} {yy} L {xx} {yy - 14} L {RAIL["-R"]} {yy - 14} L {RAIL["-R"]} {yy}" stroke="#888" stroke-width="2.2" fill="none"/>')
o.append(f'<rect x="{(xx + RAIL["-R"]) / 2 - 7}" y="{yy - 23}" width="14" height="18" rx="5" fill="#f0c419" stroke="#8a6d1f"/>')
t((xx + RAIL["-R"]) / 2 + 30, yy - 18, "100 nF", 10, "start")
# the two sides' rails are separate on a breadboard: join them at the bottom
for (l, r, col, yy) in (("-L", "-R", "#222", y(22)), ("+L", "+R", "#d32f2f", y(21))):
    o.append(f'<path d="M {RAIL[l]} {yy} L {RAIL[l]} {yy + 0.5 * P} L {RAIL[r]} {yy + 0.5 * P} L {RAIL[r]} {yy}" stroke="{col}" stroke-width="3.2" fill="none"/>')
    for xx in (RAIL[l], RAIL[r]):
        o.append(f'<circle cx="{xx}" cy="{yy}" r="4" fill="{col}" stroke="#222"/>')
t((x("e") + x("f")) / 2, y(22) + 1.25 * P, "join left and right rails: − to −, + to +", 11, weight="bold", fill="#d81b60")
# 100 ohm b3 -> b10 (220 was too slow through Sally's cable, 12-15), output wire a10 -> main h48
res(h("b3"), h("b10"), ["#7b4a2a", "#222222", "#7b4a2a"])
t(x("b") + 14, y(7), "100 Ω", 10.5, "start", weight="bold")

# 10 k ohm pull-down on 1A (c2 -> left - rail, landing between rows 3 and 4)
res(h("c2"), (RAIL["-L"], (y(3) + y(4)) / 2), ["#7b4a2a", "#222222", "#f08c00"])
t(RAIL["-L"] - 10, (y(3) + y(4)) / 2 + 16, "10 kΩ", 10.5, "end", weight="bold")
# 1 k ohm (pin 9 test): +L -> row 20
res((RAIL["+L"], y(20)), h("a20"), ["#7b4a2a", "#222222", "#d32f2f"])
t(x("a") - 0.75 * P, y(20) - 12, "1 kΩ", 10.5, weight="bold")
# wires to the main board: they leave the small board to the left, with what they go to
EDGE = RAIL["-L"] - 0.9 * P


def off(n, label, col, dy):
    xx, yy = h(n)
    ye = yy + dy
    o.append(f'<path d="M {xx} {yy} L {xx - 0.5 * P} {ye} L {EDGE - 30} {ye}" stroke="{col}" stroke-width="3.2" fill="none" stroke-linejoin="round"/>')
    o.append(f'<circle cx="{xx}" cy="{yy}" r="4" fill="{col}" stroke="#222"/>')
    o.append(f'<path d="M {EDGE - 30} {ye - 6} L {EDGE - 42} {ye} L {EDGE - 30} {ye + 6} Z" fill="{col}"/>')
    t(EDGE - 48, ye + 4, label, 12, "end", weight="bold", fill=col)


off("a2", "to main board b48 (wire C)", NEW, 0)
off("a10", "to main board h48 (wire D)", NEW, 0)
off("c20", "to main board i58 (wire E, 6a only)", "#f08c00", 14)
# the rails' feeds, also from the main board
for r, lab, col, yy in (("+L", "from main board i1 (wire A: row 1, VBUS 5 V)", "#d32f2f", y(13)), ("-L", "from main board outer-left GND rail (wire B)", "#222", y(15))):
    o.append(f'<path d="M {RAIL[r]} {yy} L {EDGE - 30} {yy}" stroke="{col}" stroke-width="3.2" fill="none"/>')
    o.append(f'<circle cx="{RAIL[r]}" cy="{yy}" r="4" fill="{col}" stroke="#222"/>')
    o.append(f'<path d="M {EDGE - 42} {yy - 6} L {EDGE - 30} {yy} L {EDGE - 42} {yy + 6} Z" fill="{col}"/>')
    t(EDGE - 48, yy + 4, lab, 12, "end", weight="bold", fill=col)
# power from the main board
xs = RAIL["+R"]
# labels outside
W = RAIL["+R"] + 9.5 * P
lx = 8
for (n, s, col) in (("a2", "← main b48 (GP15)", NEW), ("a10", "→ main h48 (to lead 1)", NEW),
                    ("a20", "→ main i58 (pin 9), 6a only", "#f08c00")):
    pass
t(20, 30, "Stage 2 small board: 74AHCT125N (and the 1 kΩ for the pin-9 test)", 16, "start", weight="bold")
notes = [("#2b2b2b", "pins: 1 1OE, 2 1A (in), 3 1Y (out), 4 2OE, 5 2A, 6 2Y, 7 GND; 8 3Y, 9 3A, 10 3OE, 11 4Y, 12 4A, 13 4OE, 14 VCC"),
         ("#d32f2f", "The + rail gets 5 V from the Pico's VBUS pin (main board row 1), NOT from the main board's 3V3 rail."),
         ("#555", "main board: take the 220 Ω out (e48–f48)")]
ny = bot + 28
for i, (c, s) in enumerate(notes):
    yy = ny + i * 20
    o.append(f'<rect x="30" y="{yy - 10}" width="12" height="12" fill="{c}"/>')
    t(50, yy, s, 12.5, "start")
H = ny + len(notes) * 20 + 10
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "stage2.svg"), "w", encoding="utf-8") as f:
    f.write(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {max(W, 880)} {H}" font-family="Noto Sans, DejaVu Sans, Arial, sans-serif">{"".join(o)}</svg>')
print("wrote stage2.svg")
