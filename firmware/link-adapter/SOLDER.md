# Sally link adapter: soldered board

The same circuit as the breadboard that passed the desk tests (two 74AHCT125 gates with 47 Ω each on pin 1), on
stripboard, with the sniffer kept. Three sessions of about an hour; each ends with checks. Layout, connection check
and drawings: `solder.py` (run it after any change: it checks every net). Design: `DESIGN.md`, *Soldered board*.

**Untested:** the layout has only been checked by the script, and the 1 kΩ/2 kΩ divider on pin 2 (instead of the
74LVC245) has never been run. Test at the desk (end of session 3) before Sally.

## Parts

| Part | Qty | Note |
|---|---|---|
| Stripboard 100 × 160 mm (39 strips × 62 holes) | 1 | uses 40 holes; cut the rest off or leave it |
| Raspberry Pi Pico 2 H (the adapter's, moved over) | 1 | |
| Female header 1 × 20, 2.54 mm | 2 | the Pico plugs in |
| 74AHCT125N + 14-pin DIP socket | 1 + 1 | |
| Resistors ¼ W: 47 Ω ×2, 1 kΩ ×2, 2 kΩ (or 1.8 kΩ) ×2, 10 kΩ ×4, 100 kΩ ×2 | 12 | |
| Capacitor 100 nF ceramic, 2.54 mm leads | 2 | |
| Solid wire: tinned bare + insulated (0.5–0.6 mm) | | links |
| Stranded wire, 5 × ~20 cm | 5 | to the DB-9 breakout |
| DB-9 **female** screw-terminal breakout | 1 | the bench cable plugs in |
| DB-9 **male** screw-terminal breakout + 9 short wires | 1 | only for sniffing: screwed pin for pin to the female one |
| Track cutter (or a 3.5–4 mm drill bit turned by hand) | | |

## How to read the drawings

- Seen from the **component side**, strips running left to right (copper underneath).
- Turn the board so the strips run left–right. Number the strips **S1–S39 from the top** and the holes **H1–H40 from the left**. Mark S1 and H1 with a pen on both sides first.
- A place is written **S22 H34**: strip 22, hole 34.
- Red ✕ = cut the track at that hole (on the copper side). Blue = wire link. Brown = resistor. Yellow = capacitor.
  Green = chip / Pico. Purple dot = a cable wire.
- Each day's drawing shows that day's parts in colour and earlier ones in grey.

![Session 1, copper side (mirrored): the 32 cuts; H1 is now at the right](solder-cuts.svg)

![Session 1, component side: cuts and wire links](solder-day1.svg)

## Session 1: cuts and wire links

**1. Cut 32 tracks** on the copper side (first drawing: the board turned over, so H1 is at the right; mark H1
and S1 on the copper side too).

| Where | Holes |
|---|---|
| H30, every strip S1–S20 (under the Pico's middle) | 20 |
| H25 on S1, S9, S10 | 3 |
| H35 on S14, S15 | 2 |
| H10 on S26–S32 (under the chip's middle) | 7 |

Check each cut: hold it to the light, then beep across it (the holes either side must **not** beep).

**2. Wire links**, shortest first (they lie flat; the short ones bare, the rest insulated):

| Link | From | To | |
|---|---|---|---|
| W2 | S7 H35 | S8 H35 | bare |
| W3 | S8 H10 | S9 H10 | bare |
| W15 | S27 H15 | S28 H15 | bare |
| W17 | S30 H15 | S31 H15 | bare |
| W16 | S28 H14 | S30 H14 | |
| W9 | S24 H8 | S26 H8 | |
| W5 | S18 H25 | S21 H25 | |
| W7 | S20 H24 | S23 H24 | |
| W10 | S26 H7 | S29 H7 | |
| W12 | S27 H5 | S30 H5 | |
| W11 | S23 H6 | S27 H6 | |
| W14 | S22 H13 | S26 H13 | |
| W6 | S19 H23 | S24 H23 | |
| W13 | S32 H4 | S39 H4 | |
| W18 | S31 H13 | S39 H13 | |
| W8 | S21 H39 | S39 H39 | along the right edge |
| W1 | S1 H34 | S22 H34 | 5 V, just right of the Pico |
| W4 | S10 H11 | S35 H11 | the longest |

**Check** (beep):

- **Must beep:** S1 H34 to S26 H11 (5 V), S21 H1 to S39 H40 (ground), S20 H1 to S30 H1 (GP15), S19 H1 to S29 H1 (GP14), S10 H1 to S35 H15 (pin 1 sense).
- **Must not beep:** S21 to S22 (ground to 5 V), S35 to S39.

![Session 2: resistors and capacitors](solder-day2.svg)

## Session 2: resistors and capacitors

Measure each resistor before it goes in (the colour bands of 1 kΩ, 10 kΩ and 100 kΩ differ only in the third band).
Bend the legs to the spacing, push flat, solder, cut the legs.

| Part | Value | From | To |
|---|---|---|---|
| R10 | 10 kΩ | S10 H36 | S13 H36 |
| R12 | 10 kΩ | S9 H37 | S13 H37 |
| R9 | 100 kΩ | S10 H38 | S14 H38 |
| R11 | 100 kΩ | S9 H39 | S15 H39 |
| R7 | 1 kΩ | S1 H22 | S5 H22 |
| R5 | 1 kΩ | S4 H21 | S10 H21 |
| R6 | 2 kΩ | S4 H20 | S8 H20 |
| R8 | 2 kΩ | S5 H19 | S9 H19 |
| R4 | 10 kΩ | S22 H4 | S26 H4 |
| R1 | 47 Ω | S28 H3 | S35 H3 |
| R2 | 47 Ω | S31 H2 | S35 H2 |
| R3 | 10 kΩ | S35 H1 | S39 H1 |
| C1 | 100 nF | S26 H14 | S27 H14 |
| C2 | 100 nF | S21 H30 | S22 H30 |

**Check** (resistance):

- S35 H5 to S39 H5: about 10 kΩ (R3).
- S22 H1 to S21 H1: no short (it may count up briefly: the capacitors charging).
- S1 H1 to S5 H1: 1 kΩ (R7). S14 H40 to S10 H35: 100 kΩ (R9).

![Session 3: socket, Pico headers, cable](solder-day3.svg)

## Session 3: socket, Pico headers, cable

1. **Chip socket** at S26–S32, H9 and H12: the notch at the top (towards S25). Solder two corner pins, check it sits flat, then the rest. The chip goes in later.
2. **Pico headers:** push both female headers onto the Pico's pins, set the Pico on the board **USB at the top**
   (S1), left row in H26, right row in H33, S1–S20. Solder the four corner pins, take the Pico out, solder the rest
   (40 joints). The Pico holds them straight.
3. **Cable wires** (stranded, ~20 cm), board end soldered, other end into the **female** DB-9 breakout's screws:

| Wire | Board | DB-9 (female breakout) |
|---|---|---|
| link out | S35 H6 | pin 1 |
| link in | S1 H1 | pin 2 |
| bench present | S14 H40 | pin 8 |
| pin 9 sense | S15 H40 | pin 9 |
| ground | S39 H10 | pin 4, and short jumpers in the screws 4–3, 4–6, 4–7 |

   Pin 5: nothing. For sniffing later: the male breakout, nine wires screw to screw (1–1 … 9–9).

**Check before power:**

- No chip, no Pico: S22 to S21 (5 V to ground) not a short; S1 H34 to Pico socket hole S1 H33 beeps (VBUS).
- Pico in, chip out, USB on: S22 to S21 reads about 5 V. Unplug.
- Chip in (notch at the top), Pico in, USB on: the adapter answers (`python3 loopback.py PORT`: internal loopback).
- A short **insulated** U-wire between pins 1 and 2 of the female DB-9: `python3 loopback.py PORT --wire`. Every byte
  must come back. Remove the wire.
- Then the desk bench stand-in and an overnight soak (as with the breadboard), before Sally.

At Sally: USB first, then the bench cable (`BUILD.md` section 5).
