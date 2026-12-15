# Sally link adapter, stage 1: breadboard build on the line-probe board

The line-probe board, as built for the recordings (libretap `docs/hardware/line-probe-build.pdf`), becomes the link
adapter with **three resistors, a capacitor and two wires** (plus a third wire for one test, then removed). Nothing is taken off: it can still record afterwards.
Design and test plan: `DESIGN.md`.

**What you need:**

- the line-probe board with its tap;
- one 220 Ω resistor (red-red-brown) and two 10 kΩ (brown-black-orange);
- one 100 nF capacitor;
- three jumper wires: two stay on the board, one is only for the bench test (step 4; a bare wire in the DB-9 also does);
- the multimeter.

![The finished board: the six additions are numbered (drawing made by `board.py`)](board.svg)

## 1. Check the board as it is

The board should be as it was at Sally on 12-14:

- Pico 2 H in rows 1–20.
- The 74LVC245 upside down, notch towards row 34.
- Capture wires **h50 → j33** (lead 1 → CH1) and **h51 → j32** (lead 2 → CH2).
- One ground wire, **h53 → right inner GND rail**.
- The flange lead off.

Beep h53 to row 3 (the Pico's GND): it must beep. Beep the GND rails to the 3V3 rail: silence.

## 2. Add the link-out path (GP15 → lead 1)

| Step | Part | From | To | Why |
|---|---|---|---|---|
| a | wire (orange) | a20 | a48 | GP15 (Pico pin 20) down to row 48 |
| b | 220 Ω | e48 | f48 | series resistor, across the centre gap |
| c | wire (orange, short) | g48 | g50 | to lead 1's row (the cable's pin 1) |

Row 48 is empty on the probe board; row 50 holds lead 1 (j50), its capture wire (h50) and its 100 kΩ (e50–f50).
g50 is free.

## 2b. Pull-downs and decoupling

| Part | From | To | Why |
|---|---|---|---|
| 10 kΩ | i50 | right **inner** GND rail | pin 1 low while the Pico is in reset or flash mode |
| 10 kΩ | i51 | right **inner** GND rail | pin 2 low while the bench is off or unplugged (else the 245 input sits at 1.65 V and chatters) |
| 100 nF | a34 (row 34 = 245 pin 20, VCC) | left **outer** GND rail | decoupling at the 74LVC245 |

(Main board rails: left outer GND, left inner 1.65 V bias, right inner GND, right outer 3V3.)

**Check:** with the multimeter on resistance, USB unplugged (the Pico stays on the board):

- a20 to j50 reads about 220 Ω;
- j50 to GND and j51 to GND read about 9–10 kΩ (the pull-down beside the bias network).

## 3. Firmware

Flash `libreir_link.uf2` (link adapter 0.4 or later; the release calls it `LibreIR-link-adapter-pico2.uf2`): hold BOOTSEL while plugging in and copy the file to the
RP2350 drive. If the Pico still runs the link sniffer, its port opened at 1200 baud also restarts it into flash
mode. The adapter answers `V` with its name (LibreIR's driver for it is not written yet).

## 4. Bench test without the bench

Plug the adapter into USB, nothing on the tap. Run `python3 loopback.py PORT` (internal loopback: no wire), then put
a short bare wire (or a bent paperclip) between **pins 1 and 2 of the tap's female DB-9** and run
`python3 loopback.py PORT --wire`: this also tests the 220 Ω, the wires, the leads and the 74LVC245. (Row 50 has no
free hole; in stage 1 a jumper h48 → g51 also works, but skips the g48–g50 wire and the leads.) Every byte must come back, acknowledged. **Remove the wire.**

## 5. At Sally

The order matters: the adapter drives pin 1 low only once it is running.

1. Vendor software closed. The PC's card connector stays **empty**: the tap's male plug is not plugged in anywhere.
2. Adapter on USB first (it holds pin 1 low).
3. The bench cable into the tap's **female** connector.
4. Laptop **on battery** (charger out), or a USB isolator: no earth loop through the bench. Measure pins 8 and 9 (`DESIGN.md` step 2), then run
   `python3 sallytest.py PORT` (PORT: `/dev/ttyACM0` on Linux, `COM3` or similar on Windows). It does `DESIGN.md`
   steps 3–6 in order and stops at the first surprise, with a log file next to it:
   - 1 the adapter and the pin 8 / 9 voltages, 2 listen, 3 one byte (`B3`) acknowledged,
   - 4 the start-up exchange, 5 `CHK501=0`, 6 `VSN` and `TST` (read-only).
   If step 3 fails (no acknowledgement of `B3`), send nothing more: go to section 6.

To go back to the PC card: unplug the cable from the tap, plug it into the card, flash the link sniffer again if you
want to record. After stage 2, first pull wires **D** and **E** out: the 74AHCT125N keeps driving pin 1 whatever the
Pico runs.

## 6. Only if the bench does not answer: pin 9 high, then 5 V (stage 2)

Do these at Sally, with the bench off and USB unplugged while you change wires, one at a time. After each, plug in
again and send `B3` once more.

**Extra parts:** a half-size breadboard with power rails (the "small board"), a 74AHCT125N (DIP-14), a 1 kΩ
(brown-black-red), a 100 Ω (brown-black-brown), a 100 nF, jumper wires.

**Small board power, both steps:** wire **A**: a jumper from **i1** on the main board (row 1, the Pico's VBUS pin, 5 V; **not** the main board's 3V3 rail) to the small board's left
**+ rail**, and wire **B** from the main board's **left outer GND rail** to its left **− rail**. The left and right rails of a
breadboard are **not** joined: add two jumpers across the bottom, left − to right −, left + to right +. Follow the printed red + and blue − on the small board, not inner/outer. Beep: + to −
is not a short. Powered, black probe on the main board's GND rail: both + rails read ~5 V, both − rails 0 V.

![Stage 2: the main board and its wires A–E to the small board (`board.py --stage2`)](board-stage2.svg)

![Stage 2 small board (drawing made by `stage2.py`)](stage2.svg)

### 6a. Pin 9 high through 1 kΩ

| Part | From | To |
|---|---|---|
| 1 kΩ | small board + rail | a20 |
| wire **E** | c20 | main board **i58** (lead 9's row) |

Send `B3`. If the bench now answers, keep it and tell me. If not, take the jumper to i58 out again (pin 9 back as it
was) and go on to 6b.

### 6b. Pin 1 at 5 V through the 74AHCT125N

The chip goes across the small board's centre gap, **notch towards row 1**: pins 1–7 in e1–e7, pins 14–8 in f1–f7 (so pin 14 is f1 and pin 8 is f7; on the right side
row *n* holds pin 15 − *n*).

| Chip pin | Name | Connect to |
|---|---|---|
| 14 | VCC | + rail (jumper j1 → + rail) |
| 7 | GND | − rail (jumper a7 → − rail) |
| 1 | 1OE (enable, active low) | − rail (jumper a1 → − rail) |
| 2 | 1A (input) | wire **C** from a2 to the main board **b48** (GP15, via the a20 → a48 wire); 10 kΩ from c2 to the left − rail (1A low while the Pico restarts) |
| 3 | 1Y (output) | **100 Ω** (brown-black-brown) from b3 to b10 (47 Ω lost bytes in the short loop; 220 Ω was too slow through Sally's cable on 12-15); wire **D** from a10 to the main board **h48** |
| 5, 9, 12 | 2A, 3A, 4A (unused inputs) | − rail: jumpers a5, j6 and j3 → − rail |
| 4, 10, 13 | 2OE, 3OE, 4OE (unused gates off) | + rail: jumpers a4, j5 and j2 → + rail |
| – | 100 nF | i1 (pin 14's row) to − rail, close to the chip |

**First**, on the main board, **take the 220 Ω out (e48–f48)** and beep e48 to f48: open. Left in, it ties the
chip's 5 V output to GP15. Row 48 is then split: its left half (a–e) is GP15, its right
half (f–j) goes through the g48 → g50 wire to lead 1. The chip sits between them.

**Check unpowered first:** chip notch towards row 1, e48–f48 open, + to − not a short. Then the cable stays off,
USB in, nothing on the tap:

- the + rail reads 4.7–5.1 V;
- the main board's **a34** (the 74LVC245's supply) still reads **3.3 V**: moving wires near rows 1–5 can knock
  out the jumper that feeds the 3V3 rail;
- pin 1 of the tap (j50) reads 0 V when idle;
- the internal loopback (`python3 loopback.py PORT`) passes;
- the wire loopback (`--wire`) passes with a jumper on the board from **i48 to g51** (chip output to lead 2: no
  connector involved), then with the test wire in the DB-9 instead. Before trusting a DB-9 result, measure pin 1 to
  pin 2 **with the wire in**: it must read near 0 Ω. A wire that reads 0 Ω on its own can still miss the socket's
  contacts, and then only a weakened copy leaks across: short bursts pass, longer ones lose the later 1s of each
  run. Take the jumper and the wire out afterwards.

The 74AHCT125N works only at 4.5–5.5 V: never power it from the 3V3 rail, not even for a test.

## If something is wrong

| Symptom | Look at |
|---|---|
| Loopback: nothing comes back | the test wire in the DB-9; the 220 Ω; a20 → a48; firmware version |
| `--wire` fails but the internal loopback passes | the test wire in the DB-9 (pins 1 and 2); the capture wire h51 → j32 (CH2 is the input); the 245 |
| At Sally: no acknowledgement of `B3` | section 6: pin 9 high, then stage 2; check pin 1 with the multimeter while idle (0 V) |
| The Pico resets or USB drops when the cable goes on | a second ground path: only h53 may go to GND; the flange lead off |
