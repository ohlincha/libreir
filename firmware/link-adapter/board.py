"""Draws board.svg: the line-probe board with the link adapter's additions (BUILD.md). Uses the line-probe drawing from
libretap (docs/hardware/src), next to this repo in the Instruments folder. Run: python3 board.py [libretap/docs/hardware/src]"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
STAGE2 = "--stage2" in sys.argv   # board-stage2.svg: the main board with the wires to the stage-2 small board
ARGS = [a for a in sys.argv[1:] if a != "--stage2"]
SRC = ARGS[0] if ARGS else os.path.join(HERE, "../../../libretap/docs/hardware/src")
sys.path.insert(0, SRC)
import link_probe as lp  # noqa: E402
import probe_parts as og  # noqa: E402
from common import svg, text  # noqa: E402

og.BANDS["220"] = ["#d32f2f", "#d32f2f", "#7b4a2a"]
P = lp.P
NEW = "#d81b60"   # the colour of everything added for the adapter

b = lp.Board(1, 59, bx=170, by=90)
o = lp.draw_board(b, default_jumpers=False)
for (a, z, c) in [("h50", "j33", "#e65100"), ("h51", "j32", "#e65100")]:   # the capture wires CH1, CH2 (already there)
    o.append(og.jumper([b.h(a), (b.x("i") + 6, b.y(int(a[1:])) - 8), (b.x("i") + 6, b.y(int(z[1:])) + 8), b.h(z)], c, 2.6))
o.append(og.jumper([b.h("h53"), (b.rail("RG"), b.y(53))], "#222", 3.0))   # the only ground wire (already there)


def callout(n, x, y):
    o.append(f'<circle cx="{x}" cy="{y}" r="10" fill="{NEW}" stroke="#fff" stroke-width="1.5"/>')
    o.append(text(x, y + 4.5, str(n), size=12, fill="#fff", weight="bold"))


# 1 wire a20 -> a48 (down the far left of column a), 2 220 ohm e48-f48, 3 wire g48 -> g50
xa = b.x("a") - 0.55 * P
o.append(og.jumper([b.h("a20"), (xa, b.y(20)), (xa, b.y(48)), b.h("a48")], NEW, 3.4))
callout(1, xa - 14, b.y(36))
if not STAGE2:
    o.append(og.resistor(*b.h("e48"), *b.h("f48"), "220"))
    callout(2, (b.x("e") + b.x("f")) / 2, b.y(48) - 20)
else:
    o.append(text((b.x("e") + b.x("f")) / 2, b.y(48) - 9, "220 Ω OUT", size=10, weight="bold", fill=NEW))
o.append(og.jumper([b.h("g48"), (b.x("g") - 9, b.y(49)), b.h("g50")], NEW, 3.4))
callout(3, b.x("g") - 24, b.y(49))
# 4, 5 pull-downs i50, i51 -> right GND rail (bent below the row so they clear column j)
for n, r in ((4, 50), (5, 51)):
    x1, y1 = b.h(f"i{r}")
    x2 = b.rail("RG")
    dy = 0.45 * P
    o.append(f'<path d="M {x1} {y1} L {x1} {y1 + dy} L {x2} {y1 + dy} L {x2} {y1}" stroke="#888" stroke-width="2.4" fill="none"/>')
    o.append(og.resistor((x1 + x2) / 2 - 16, y1 + dy, (x1 + x2) / 2 + 16, y1 + dy, "10k"))
    o.append(f'<circle cx="{x1}" cy="{y1}" r="3.2" fill="#555"/><circle cx="{x2}" cy="{y1}" r="3.2" fill="#555"/>')
callout("4", b.rail("R3") + 3.6 * P, b.y(50))
callout("5", b.rail("R3") + 3.6 * P, b.y(51))
# 6 100 nF a34 -> left GND rail
x1, y1 = b.h("a34")
x2 = b.rail("LG")
o.append(f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y1}" stroke="#888" stroke-width="2.2"/>')
mx = (x1 + x2) / 2
o.append(f'<rect x="{mx - 7}" y="{y1 - 9}" width="14" height="18" rx="5" fill="#f0c419" stroke="#8a6d1f"/>')
o.append(f'<circle cx="{x1}" cy="{y1}" r="3.2" fill="#555"/><circle cx="{x2}" cy="{y1}" r="3.2" fill="#555"/>')
callout(6, mx, y1 + 20)

if STAGE2:
    SB = "#1f6fd1"

    def to_small(hole_xy, letter, side):
        x, y = hole_xy
        o.append(f'<circle cx="{x}" cy="{y}" r="7" fill="{SB}" stroke="#fff" stroke-width="2"/>')
        ex = x + (60 if side == "r" else -60)
        o.append(f'<line x1="{x}" y1="{y}" x2="{ex}" y2="{y}" stroke="{SB}" stroke-width="3.2"/>')
        o.append(f'<circle cx="{ex}" cy="{y}" r="11" fill="{SB}" stroke="#fff" stroke-width="1.5"/>')
        o.append(text(ex, y + 4.5, letter, size=12, fill="#fff", weight="bold"))

    to_small(b.h("i1"), "A", "r")
    to_small((b.rail("LG"), b.y(47)), "B", "l")
    to_small(b.h("b48"), "C", "l")
    to_small(b.h("h48"), "D", "r")
    to_small(b.h("i58"), "E", "r")

# key
ky = b.height() + 0.4 * P
keys = [("1", "wire a20 → a48 (GP15, link out)"), ("2", "220 Ω e48–f48" + (": OUT for stage 2" if STAGE2 else "")), ("3", "wire g48 → g50 (to lead 1)"),
        ("4", "10 kΩ i50 → right GND rail"), ("5", "10 kΩ i51 → right GND rail"), ("6", "100 nF a34 → left GND rail")]
for i, (n, s) in enumerate(keys):
    x = 30 + (i % 2) * 300
    y = ky + (i // 2) * 24
    callout(n, x, y)
    o.append(text(x + 16, y + 4.5, s, size=12, anchor="start"))
y = ky + 3 * 24 + 6
o.append(text(30, y, "Already on the board: capture wires h50 → j33 and h51 → j32 (orange), ground h53 → right GND rail (black).",
              size=11, anchor="start", fill="#444"))
o.append(text(30, y + 18, ("Stage 2: only the 220 Ω comes out." if STAGE2 else "Nothing on the board is removed.") + " The tap's male DB-9 stays unplugged; the bench cable goes into the female.",
              size=11, anchor="start", fill="#444"))
o.append(text(20, 30, "Link adapter, stage 2: the main board and its wires to the small board" if STAGE2 else
              "Link adapter, stage 1: the line-probe board with six additions", size=17, anchor="start", weight="bold"))
if STAGE2:
    y += 44
    o.append(text(30, y, "Wires to the small board (blue letters):", size=13, anchor="start", weight="bold", fill="#1f6fd1"))
    for k, line in enumerate(["A  i1 (Pico VBUS, 5 V) → small board left + rail", "B  left GND rail → small board left − rail",
                              "C  b48 (GP15) → small board a2 (chip input)", "D  h48 (to lead 1) → small board a10 (after the 220 Ω)",
                              "E  i58 (pin 9) → small board c20: only for test 6a"]):
        o.append(text(40, y + 20 + k * 19, line, size=12, anchor="start"))
    y += 20 + 5 * 19
W = 720
with open(os.path.join(HERE, "board-stage2.svg" if STAGE2 else "board.svg"), "w", encoding="utf-8") as f:
    f.write(svg(W, y + 34, "".join(o)))
print("wrote", "board-stage2.svg" if STAGE2 else "board.svg")
