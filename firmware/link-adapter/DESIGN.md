# Sally link adapter, version 2: design

The adapter replaces the PC's interface card: a Raspberry Pi Pico 2 between a USB port and Sally's 9-pin link cable.
LibreIR then speaks the bench's own text dialogue through it. Version 1 (this folder's `main.c` up to 0.2) assumed
the card's board protocol ran over the cable. The recordings of 2026-12-14 showed that it does not
(`protocols/sally.md`, *On the wire*), so version 2 is a different, simpler adapter.

**Status:** design and firmware 0.4 (built, not yet run on a Pico; reviewed by codex and agy); nothing has been sent to the bench yet. The
breadboard build is in `BUILD.md`.

## What the cable carries (recorded 2026-12-14)

| Pin | Direction | Use |
|---|---|---|
| 1 | adapter → bench | link out: data bytes and acknowledgements |
| 2 | bench → adapter | link in: data bytes and acknowledgements |
| 3, 4, 6, 7 | | ground at the bench; on the current tap board only pin 4 is wired to its ground (12-18 desk check: pin 3 reads ~118 kΩ to pin 2) |
| 5 | | never driven: leave open |
| 8 | bench → adapter | ~4.6 V while the bench is on: read it as "bench present" |
| 9 | adapter → bench | 4.7–5 V from the card whenever the PC is on; meaning not known. Stage 1 leaves it open (see the test plan) |

- **Levels:** 0 / ~5 V; the line idles low.
- **Framing:** transputer-style link at 10 Mbit/s. A byte is `1 1 d0…d7 0` (LSB first, 1.1 µs); an acknowledgement on
  the other wire is `1 0`. A sender sends its next byte only after the previous one is acknowledged.
- **Acknowledging the bench:** the card acknowledges stream bytes 0.5 µs after they start (overlapped), so the bench
  sends the two bytes of a value back to back. The adapter does the same, in PIO, without the CPU.
- **The dialogue:**
  1. Start-up: `B3`; `88` → bench `1` 0D; `D8` → bench `D8`; `E0`; `B0` → bench `TC VSN 1.86` 0D 0D.
  2. A command: `C8` text `0D` → the bench sends `00` when it is done. That takes ~2 ms for most commands and up to
     ~20 s for mechanical ones (`DTC`, `APT`, `SNR`). The adapter then sends `A8` → bench
     `STA` 0D `00` 0D [`ANS` 0D reply 0D].
  3. Scans: after `RDY`, `SCL=n` and `TBW`, the PC sends `E0 78` to start scanning. The bench then streams int16
     LE values, 2·n per scan, one every 50 µs at `VEL=6` (10 kHz) or every 100 µs at `VEL=4` (5 kHz).
     - In a measurement each `E0 78` brings two scans (forward and back). The card sends the next `E0 78` as soon as
       the second ends; after the last pair it sends `E0` alone.
     - In Check Signal each `E0 78` brings one scan. The card sends `E0` ~12 ms after it ends, then `E0 78` 0.2 s later.
     - So `E0 78` = scan, `E0` = stop scanning (as read from the 12-14 recording; the meaning of `78` itself is not
       known).
  4. `LSO` ends a run; then `SCL=2000` returns the bench to idle. The software's Stop and Abort send no command of
     their own: no more `E0 78`, then `E0`, `LSO`, `SCL=2000`, as at a normal end.
- **Throughput:** at most 40 kB/s, well within USB Full Speed.
- **Power-on:** the bench sends one stray acknowledgement on pin 2 at power-on. The adapter ignores it.

## Block diagram

```
 USB (LibreIR) ── Pico 2 ──┬─ PIO TX (GP15) ── driver ── R 100 Ω ──────────── pin 1  link out
                           ├─ PIO RX (GP3)  ── 74LVC245 (3.3 V, 5 V-tolerant in) ── pin 2  link in
                           ├─ ADC           ── divider ───────────────────────────── pin 8  bench present
                           └─ GND ───────────────────────────────────────────────── pins 3, 4, 6, 7
```

The **driver** for pin 1 depends on the stage:

- **Stage 1 (breadboard, parts at hand):** no driver chip. The Pico drives pin 1 at 3.3 V (12 mA drive, fast
  edges) through 220 Ω. This works only if the bench's input reads 2.0 V as a 1. A transputer-style link input
  does, but Sally's actual receiver is not known. The bench's acknowledgement of our first byte shows at once
  whether it does.
- **Stage 2 (if stage 1 is not read, and on the final board):** one gate of a 74AHCT125 at 5 V (VBUS). Its inputs
  read 3.3 V as high (TTL levels); a **100 Ω** series resistor goes at its output, close to the connector. 47 Ω lost about 1 byte in 1000 through the short cable loop on 12-14 (the fast 5 V edges reflect); 220 Ω passed that loop but was too slow through Sally's real cable on 12-15 (isolated single 1 bits lost at the bench end: `B3` acked, `88` not, or acked with no answer); 100 Ω: the whole start-up dialogue at once.

The 220 Ω in stage 1 also limits the current to ~23 mA if a wrong pin is ever driven against 5 V. That is a fault
limit, not a state to stay in: it is about twice the RP2350's rating per pin. The RP2350's inputs are 5 V-tolerant
only while it is powered (the ADC pins never), and its outputs are not meant to fight 5 V. With the cable's
~100 pF, the 220 Ω plus the pin's own ~50 Ω give a time constant of ~27 ns, i.e. a 10–90 % edge of ~60 ns against
100 ns bits. That is workable, but marginal for the 100 ns acknowledgement pulses, and another reason for stage 2.

## Circuit (stage 1, on the line-probe board)

The line-probe board (libretap `docs/hardware/line-probe-build.pdf`) already has every part the adapter needs. The
tap's female connector takes the bench cable; its male connector stays **unplugged** (the PC card is out of the path).

| Function | From | Through | To |
|---|---|---|---|
| Link out | Pico GP15 (pin 20, row 20) | wire a20 → a48; 220 Ω e48–f48; wire g48 → g50 | lead 1 (row 50) |
| Link in | lead 2 (row 51) | capture wire h51 → j32 (245 A2) | 245 B2 → GP3 (CH2) |
| Pull-downs | rows 50 and 51 | 10 kΩ i50 → right GND rail, 10 kΩ i51 → right GND rail | GND |
| Bench present | lead 8 (row 57) | measuring row (100 kΩ / 10 kΩ to the bias), 74HC4051 Y7 | GP26 (ADC) |
| Ground | lead 4 (row 53) | h53 → right inner GND rail (the only ground wire) | Pico GND |

Pins 5 and 9 stay as on the probe board: measured, not driven. Pin 9 stays sense-only until its role is known.

**The pull-downs** keep both link wires at a clear low (~0.15 V) when nothing drives them. Without them, each
probe-board lead sits at the bias (1.65 V) through 110 kΩ: halfway between the 74LVC245's thresholds. Pin 2 would
then chatter while the bench is off or unplugged, and the adapter would acknowledge noise. The same holds for pin 1
while the Pico is in reset or in flash mode. They load the drivers by 0.3–0.5 mA.

The capture wire h50 → j33 (pin 1 → CH1) can stay: it is not used by the adapter, but the link sniffer can read
pin 1 with it later. The adapter drives GP15 low as soon as it starts. Plug the adapter into USB before the cable
goes onto the bench.

## Parts list

| Part | Stage 1 | Final board |
|---|---|---|
| Raspberry Pi Pico 2 (RP2350; the firmware uses an RP2350-only PIO feature) | the probe board's Pico 2 H | 1 |
| 74LVC245 (pin 2 in) | on the board | 1 |
| 74AHCT125 (pin 1 out at 5 V; a spare gate could drive pin 9) | – | 1 |
| Resistor 220 Ω (stage 1 series) / 100 Ω (after the 74AHCT125 in stage 2) | 1 | 1 |
| Resistors 100 kΩ + 10 kΩ (pins 8 and 9 to the ADC) | on the board | 2 + 2 |
| Resistors 10 kΩ, pull-downs on pins 1 and 2 | 2 | 2 |
| DB-9 female (the bench cable plugs in) | the tap's female | 1 |
| 100 nF decoupling at each chip | 1 (at the 74LVC245, VCC to GND) | 2 |
| Optional: USB isolator (ADuM3160 type, Full Speed) between the PC and the adapter | – | if ground noise shows |

## Soldered board (planned 12-19; untested)

The line-probe parts (74HC4051, bias network, 100 kΩ measuring dividers, capture wires) go; the driver stays as on
the breadboard that passed the desk tests and the 78 400-test soak (0.6.11/0.6.12):

| Function | Parts |
|---|---|
| Pin 1 out | GP15 → both inputs of two 74AHCT125 gates (5 V from VBUS), each output through 47 Ω, joined → pin 1; both OE (1OE and 2OE) on GP14 with 10 kΩ to 5 V (on the breadboard 2OE is tied to ground, so `L 1` turns only gate 1 off); 10 kΩ pin 1 → GND; 100 nF at the chip |
| Pin 2 in | 1 kΩ series + 2 kΩ to GND → GP3 (replaces the 74LVC245 and its 10 kΩ pull-down; untested) |
| Pin 8 | 10 kΩ / 10 kΩ → GP26 (2.3 V with the bench on) |
| Ground | pins 3, 4, 6, 7 → GND; nothing to the shell |
| Pins 5, 9 | not connected |
| Sniffer (kept) | a male DB-9 wired pin for pin to the female (the PC card's cable); pin 1 → 1 kΩ + 2 kΩ to GND → GP2. The firmware's sniffer mode reads GP2 (pin 1) and GP3 (pin 2) with the driver off |

USB first, then the bench cable (the divider feeds GP3 even with the Pico unpowered). Desk-test with the stand-in
and an overnight soak before Sally.

## Firmware (version 2)

The firmware is for the Pico 2 only: it uses the RP2350's PIO version 1 (`mov x, status` on an IRQ flag, an IRQ to
the next PIO block). The system clock is 80 MHz, within spec, with integer PIO dividers. Two state machines in two
PIO blocks, because together they need 46 instructions and a block holds 32:

- **RX (pin 2), PIO 0:** the link sniffer's receiver (`../link-sniffer/sniff.pio`, 8 cycles per bit,
  spike-proof, stop bit checked). At cycle 13 of every data byte it raises IRQ 0 of PIO 1: "acknowledge wanted".
- **TX (pin 1), PIO 1:** 2 cycles per bit, in a loop:
  1. If IRQ 0 is raised: clear it and send `1 0` (an acknowledgement). Since 0.6.3 this starts right after the
     bench's byte has ended (~1.1 µs after it began). The card acknowledged 0.3–0.5 µs in; at Sally (12-16) our
     acknowledgement's edges on pin 1 then flipped bits 2–3 (0→1) of the byte arriving on pin 2. The sender waits for
     the acknowledgement, so a later one is allowed.
  2. Else, if a word waits in the TX FIFO: check IRQ 0 once more (an acknowledgement still goes first), then send
     the byte (`1 1 d0…d7 0`).
  3. An acknowledgement wanted while our own byte is on the wire goes out right after its stop bit, up to ~1.7 µs
     after the bench's byte began. That can happen only if both ends start a byte at the same moment.
- **0.6.5/0.6.6, deaf during our acknowledgement:** after a byte the receiver waits until the transmitter says its
  acknowledgement is over (IRQ 1 of PIO 0), 50 ns after its fall (0.6.6; 100 ns in 0.6.5): at Sally (12-16) the
  acknowledgement's edges on pin 1 reached pin 2 and were taken for a start. Restarting the receiver clears that
  IRQ too (0.6.6). `K` puts word 2 into the transmitter's FIFO (0.6.6; was a forced IRQ). Self-test: `L` 1 (own pin)
  or 2 (cable, pins 1-2 joined) makes the returning byte stand for the acknowledgement the receiver cannot hear.
  0.6.7 (second review): leaving sniffer mode turns loopback off; `L` above 2 is an error; `K` sends nothing when a
  bench byte's acknowledgement is already due. A bench byte arriving in the few µs between that check and the
  transmitter reading `K` can still give two acknowledgements: `K` is for manual recovery only, never in a run.
- **Writes and flow control:** a `W` frame arrives whole before anything is sent: a cut frame sends nothing. Core 1
  then puts one byte at a time into the TX FIFO, each only after RX has reported the bench's acknowledgement of
  the previous one. If an acknowledgement doesn't come within 200 ms, the rest of the write is dropped and LibreIR
  gets status 1. A late acknowledgement afterwards counts as stray.
- **Received bytes:** core 1 keeps them in a 256 KiB ring (6 s of stream). Core 0 hands them to LibreIR (`R`) and
  frees them only once the USB write has gone through. A full PIO FIFO or a full ring is counted as a loss (`E`).
- **USB frames** (`main.c` header): `W` bytes (send, each acknowledged), `R` n timeout (receive), `A` (bytes
  waiting), `G` pin (pin 8 / pin 9 voltage in mV), `X` (forget waiting bytes), `E` (error counts: broken bytes,
  losses, stray and late acknowledgements), `L` (internal loopback for tests), `V` (version). A frame with the
  wrong length is skipped whole and answered with status 2. Version 1's
  `P`/`C`/`Q`/`S` are gone: the roles are known now. `src/core/sallylink.*` follows when LibreIR's driver is written.
- **Self-test** (`loopback.py`): with `L` the receiver listens to the adapter's own output pin, so no wire or bench
  is needed. Or put a wire from lead 1 to lead 2 (`--wire`). The adapter acknowledges its own bytes, and what it
  sends must come back. It is a smoke test only: its own acknowledgement always follows the end of its own byte, so
  overlapped acknowledgements and back-to-back bytes from a peer need a second Pico (test plan, step 1).

## LibreIR's side

The card used to do the following work; LibreIR does it now, in a new driver beside the board protocol:

1. **Start-up and commands:** the start-up exchange, then `C8 text 0D` / `00` / `A8` / reply for every command. The
   commands are the ones the recordings show for each setting: aperture `APT`, detector `DTC`, scanner speed `VEL`,
   gain `GNS`/`SGP`/`SGW`, resolution `SAS`/`SCL`, sample position `SNR`, and `TST`, `RDY`, `TBW`, `LSO`.
2. **Scans:** `E0 78` for each pair of scans (one scan in Check Signal), read 2·n values per scan, `E0` after the
   last, co-add the requested number of scans, then `LSO` and `SCL=2000`. An odd scan count: see how the card does
   it (not recorded yet).
3. **Transform:** the values are the interferogram at two points per laser fringe. LibreIR's existing transform
   (phase correction, apodization, zero filling) turns them into the single channel, then absorbance against the
   background.
4. **Stop / Abort:** no more `E0 78`; `E0`, `LSO`, `SCL=2000` (what the software does).
5. **Simulator:** a bench simulator that speaks this dialogue, so the driver can be tested offline.

## Test plan

Every step stops at the first surprise.

1. **On the desk:**
   - `loopback.py` (internal, then `--wire`).
   - Then a second Pico 2 as a stand-in for the bench, on two wires. It sends back-to-back bytes and pairs at the
     stream's rate and acknowledges our bytes. Check our acknowledgements' delay (0.3–0.5 µs after its byte
     starts), that no byte is lost or broken, and what happens with a missing acknowledgement. This needs a small
     test firmware, still to be written.
2. **Pin 9 and pin 8, adapter out of the path, software closed:** with only the bench cable on the tap, measure
   pins 8 and 9 to ground (bench on and off), and pin 9's resistance to ground with the bench off. This tells
   whether pin 9 is an input that needs a high level, and how much current it takes.
3. **Listen first:** adapter in, TX held low. Bench power-on: expect only the stray acknowledgement on pin 2.
4. **One byte:** send `B3` and expect the bench's acknowledgement on pin 2 (counted in `E` as no late
   acknowledgement, `W` status 0). If no acknowledgement comes, there are two possible causes. First pin 9: the card holds it at ~5 V
   whenever the PC is on, and the bench may need it before it listens. If step 2 showed it is an input, hold it high
   through 1 kΩ to VBUS and try again. If there is still no acknowledgement, it is the level: stage 2 (74AHCT125 at
   5 V).
5. **Start-up exchange:** `88` → `1`, `D8` → `D8`, `E0`, `B0` → `TC VSN 1.86`. Compare byte for byte with the
   recordings.
6. **Read-only commands:** `VSN` → `VSNI 66V/1.86`, `TST` → `TST0`.
7. **Set-up commands**, one at a time, each the same value the software sent on 12-14: `APT`, `DTC`, `VEL`, and so on.
8. **Check signal:** `RDY`, `SCL=2000`, `TBW`, `E0 78`; 4000 values every 50 µs; `E0`; 0.2 s; `E0 78` again. If
   the bench stops after one scan, look at the `E0` / `E0 78` order first. To compare the timing with the card's,
   run the link sniffer on a second Pico and a second tap on the same cable.
9. **Data check, before LibreIR's spectra are trusted:** the 12-14 interferograms are noise only (no centreburst),
   both on the wire and in the saved files, because the diffuse-reflectance accessory held no sample. So put a
   reflecting reference in the accessory (or use the transmission compartment), and record one background with the
   vendor software and the sniffer together. Confirm that the wire values, co-added,
   give the saved interferogram: scale, sign, start point, and two points per fringe. Then measure the same sample
   with LibreIR and with the vendor software, and compare the spectra.
10. **Long runs:** 100 scans at `VEL=6` and at `VEL=4`; no lost or late acknowledgements (the bench would stall),
    no ring overflow.

## Ground

- Connect only the cable's ground pins to the adapter's GND. Nothing goes to the connector shell or the flange.
- On 12-14, a ground wire on the 3.3 V rail put Sally's ground at +3.3 V, and with the flange lead on, 3.3 V was
  shorted through Sally's chassis.
- With the power off, beep every ground wire to the Pico's GND and check that it is open to 3.3 V. Only then put
  the cable on.
- Stage 1 uses pin 4 alone.
- The final board ties pins 3, 4, 6 and 7 together at GND: these are the cable's return wires, and using all four
  is better for 10 Mbit/s. That is no loop, as long as they are all ground at the bench (beep them there first).
- Sally's ground is earthed through its chassis, so a mains-earthed laptop makes an earth loop through the USB
  cable. Run the laptop on battery, or add the USB isolator, with power for the adapter side and protective earth
  left intact.
