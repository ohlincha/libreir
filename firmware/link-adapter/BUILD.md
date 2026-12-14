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
| 10 kΩ | i50 | right GND rail | pin 1 low while the Pico is in reset or flash mode |
| 10 kΩ | i51 | right GND rail | pin 2 low while the bench is off or unplugged (else the 245 input sits at 1.65 V and chatters) |
| 100 nF | a34 (row 34 = 245 pin 20, VCC) | left GND rail | decoupling at the 74LVC245 |

**Check:** with the multimeter on resistance and the Pico unplugged:

- a20 to j50 reads about 220 Ω (220 Ω in series with 10 kΩ to ground);
- j50 to GND reads about 10 kΩ;
- j51 to GND reads about 10 kΩ.

## 3. Firmware

Flash `libreir_link.uf2` (link adapter 0.4 or later; the release calls it `LibreIR-link-adapter-pico2.uf2`): hold BOOTSEL while plugging in and copy the file to the
RP2350 drive. If the Pico still runs the link sniffer, its port opened at 1200 baud also restarts it into flash
mode. The adapter answers `V` with its name (LibreIR's driver for it is not written yet).

## 4. Bench test without the bench

Plug the adapter into USB, nothing on the tap. Run `python3 loopback.py PORT` (internal loopback: no wire), then put
a short bare wire (or a bent paperclip) between **pins 1 and 2 of the tap's female DB-9** and run
`python3 loopback.py PORT --wire`: this also tests the 220 Ω, the wires, the leads and the 74LVC245. (Row 50 has no
free hole; a jumper h48 → g51 also works but leaves out the 220 Ω and the g48–g50 wire.) Every byte must come back, acknowledged. **Remove the wire.**

## 5. At Sally

The order matters: the adapter drives pin 1 low only once it is running.

1. Vendor software closed. The PC's card connector stays **empty**: the tap's male plug is not plugged in anywhere.
2. Adapter on USB first (it holds pin 1 low).
3. The bench cable into the tap's **female** connector.
4. Follow the test plan in `DESIGN.md` from step 2. Stop at the first surprise. In particular, if the bench does
   not acknowledge the first byte (`B3`), do not send more: the 3.3 V level is probably too low, and stage 2 (a
   74AHCT125 at 5 V) comes first.

To go back to the PC card: unplug the cable from the tap, plug it into the card, flash the link sniffer again if you
want to record.

## If something is wrong

| Symptom | Look at |
|---|---|
| Loopback: nothing comes back | the test wire in the DB-9; the 220 Ω; a20 → a48; firmware version |
| `--wire` fails but the internal loopback passes | the test wire in the DB-9 (pins 1 and 2); the capture wire h51 → j32 (CH2 is the input); the 245 |
| At Sally: no acknowledgement of `B3` | level: go to stage 2; check pin 1 with the multimeter while idle (0 V) |
| The Pico resets or USB drops when the cable goes on | a second ground path: only h53 may go to GND; the flange lead off |
