# Sally link adapter, version 2: design

The adapter replaces the PC's interface card: a Raspberry Pi Pico 2 between a USB port and Sally's 9-pin link cable.
LibreIR then speaks the bench's own text dialogue through it. Version 1 (this folder's `main.c` up to 0.2) assumed
the card's board protocol ran over the cable. The recordings of 2026-12-14 showed that it does not
(`protocols/sally.md`, *On the wire*), so version 2 is a different, simpler adapter.

**Status:** design and firmware 0.3 (built, not yet run on a Pico); nothing has been sent to the bench yet. The
breadboard build is in `BUILD.md`.

## What the cable carries (recorded 2026-12-14)

| Pin | Direction | Use |
|---|---|---|
| 1 | adapter → bench | link out: data bytes and acknowledgements |
| 2 | bench → adapter | link in: data bytes and acknowledgements |
| 3, 4, 6, 7 | | ground |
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
  4. `LSO` ends a run (Stop and Abort send nothing else); then `SCL=2000` returns the bench to idle.
- **Throughput:** at most 40 kB/s, well within USB Full Speed.
- **Power-on:** the bench sends one stray acknowledgement on pin 2 at power-on. The adapter ignores it.

## Block diagram

```
 USB (LibreIR) ── Pico 2 ──┬─ PIO TX (GP15) ── driver ── R 220 Ω ──────────── pin 1  link out
                           ├─ PIO RX (GP3)  ── 74LVC245 (3.3 V, 5 V-tolerant in) ── pin 2  link in
                           ├─ GP2           ── 74LVC245 ─────────────────────────── pin 1  (read back what we send)
                           ├─ ADC           ── divider ───────────────────────────── pin 8  bench present
                           └─ GND ───────────────────────────────────────────────── pins 3, 4, 6, 7
```

The **driver** for pin 1 depends on the stage:

- **Stage 1 (breadboard, parts at hand):** no driver chip. The Pico drives pin 1 at 3.3 V through 220 Ω. A
  transputer-style link input reads 2.0 V as a 1, so 3.3 V should do. The bench's acknowledgement of our first
  byte shows at once whether it does.
- **Stage 2 (if stage 1 is not read, and on the final board):** one gate of a 74AHCT125 at 5 V (VBUS). Its inputs
  read 3.3 V as high (TTL levels); a 33–47 Ω series resistor goes at its output, close to the connector.

The 220 Ω in stage 1 also limits the current to ~23 mA if a wrong pin is ever driven against 5 V. That is a fault
limit, not a state to stay in: it is about twice the RP2350's rating per pin. The RP2350's inputs are 5 V-tolerant,
but its outputs are not meant to fight 5 V. With the cable's ~100 pF it gives ~22 ns
edges, against 100 ns bits.

## Circuit (stage 1, on the line-probe board)

The line-probe board (libretap `docs/hardware/line-probe-build.pdf`) already has every part the adapter needs. The
tap's female connector takes the bench cable; its male connector stays **unplugged** (the PC card is out of the path).

| Function | From | Through | To |
|---|---|---|---|
| Link out | Pico GP15 (pin 20, row 20) | wire a20 → a48; 220 Ω e48–f48; wire g48 → g50 | lead 1 (row 50) |
| Link in | lead 2 (row 51) | capture wire h51 → j32 (245 A2) | 245 B2 → GP3 (CH2) |
| Read-back | lead 1 (row 50) | capture wire h50 → j33 (245 A1) | 245 B1 → GP2 (CH1) |
| Bench present | lead 8 (row 57) | measuring row (100 kΩ / 10 kΩ to the bias), 74HC4051 Y7 | GP26 (ADC) |
| Ground | lead 4 (row 53) | h53 → right inner GND rail (the only ground wire) | Pico GND |

Pins 5 and 9 stay as on the probe board (measured, not driven). The adapter drives GP15 low as soon as it starts,
so pin 1 idles low. Before that, pin 1 floats at the bias (1.65 V) through 110 kΩ. So plug the adapter into USB
before plugging the cable into the bench.

## Parts list

| Part | Stage 1 | Final board |
|---|---|---|
| Raspberry Pi Pico 2 (RP2350; the firmware uses an RP2350-only PIO feature) | the probe board's Pico 2 H | 1 |
| 74LVC245 (pin 2 in, pin 1 read-back) | on the board | 1 |
| 74AHCT125 (pin 1 out at 5 V; a spare gate could drive pin 9) | – | 1 |
| Resistor 220 Ω (stage 1 series) / 47 Ω (after the 74AHCT125) | 1 | 1 |
| Resistors 100 kΩ + 10 kΩ (pin 8 to the ADC) | on the board | 1 + 1 |
| DB-9 female (the bench cable plugs in) | the tap's female | 1 |
| 100 nF decoupling at each chip | – | 2 |
| Optional: USB isolator (ADuM3160 type, Full Speed) between the PC and the adapter | – | if ground noise shows |

## Firmware (version 2)

The firmware is for the Pico 2 only, because TX uses the RP2350's `mov x, status` on an IRQ flag. It uses two PIO
state machines in one block:

- **RX (pin 2):** the link sniffer's receiver (`../link-sniffer/sniff.pio`, `sniff_rx`, 8 cycles per bit,
  spike-proof, stop bit checked). It also raises IRQ 0 at cycle 12 of every data byte: "acknowledge wanted".
- **TX (pin 1):** 2 cycles per bit, in a loop:
  1. If IRQ 0 is raised: clear it and send `1 0` (an acknowledgement). This starts ~0.3–0.5 µs after the bench's
     byte began, as the card's does.
  2. Else, if a word waits in the TX FIFO: send the byte (`1 1 d0…d7 0`).
  3. An acknowledgement wanted during our own byte goes out right after its stop bit.
- **Flow control:** the CPU (core 1) puts the next byte into the TX FIFO only after RX has reported the bench's
  acknowledgement of the previous one. The timeout is 200 ms per byte; a byte not acknowledged in time is an error
  reported to LibreIR.
- **Received bytes:** core 1 stamps them (µs) into a 256 KiB ring, which holds 6 s of stream. Core 0 sends them to
  LibreIR over USB as they come.
- **USB frames** (`main.c` header): `W` bytes (send, each acknowledged), `R` n timeout (receive), `A` (bytes
  waiting), `G` pin (pin 8 / pin 9 voltage in mV), `X` (forget waiting bytes), `E` (error counts: broken bytes,
  ring overflows, stray acknowledgements), `L` (internal loopback for tests), `V` (version). Version 1's
  `P`/`C`/`Q`/`S` are gone: the roles are known now. `src/core/sallylink.*` follows when LibreIR's driver is written.
- **Self-test** (`loopback.py`): with `L` the receiver listens to the adapter's own output pin, so no wire or bench
  is needed. Or put a wire from lead 1 to lead 2 (`--wire`). The adapter acknowledges its own bytes, and what it
  sends must come back.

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
4. **Stop / Abort:** stop scanning, then `LSO`, `SCL=2000`.
5. **Simulator:** a bench simulator that speaks this dialogue, so the driver can be tested offline.

## Test plan

Every step stops at the first surprise.

1. **On the desk:** `loopback.py` (internal, then `--wire`), and the timing of our acknowledgements measured with
   the link sniffer on a second Pico (back-to-back bytes, acknowledgement 0.2–0.5 µs after a byte's start).
2. **Pin 9 and pin 8, adapter out of the path, software closed:** with only the bench cable on the tap, measure
   pins 8 and 9 to ground (bench on and off), and pin 9's resistance to ground with the bench off. This tells
   whether pin 9 is an input that needs a high level, and how much current it takes.
3. **Listen first:** adapter in, TX held low. Bench power-on: expect only the stray acknowledgement on pin 2.
4. **One byte:** send `B3` and expect the bench's acknowledgement on pin 2. Read-back on GP2 confirms the byte left
   as sent. If no acknowledgement comes, there are two possible causes. First pin 9: the card holds it at ~5 V
   whenever the PC is on, and the bench may need it before it listens. If step 2 showed it is an input, hold it high
   through 1 kΩ to VBUS and try again. If there is still no acknowledgement, it is the level: stage 2 (74AHCT125 at
   5 V).
5. **Start-up exchange:** `88` → `1`, `D8` → `D8`, `E0`, `B0` → `TC VSN 1.86`. Compare byte for byte with the
   recordings.
6. **Read-only commands:** `VSN` → `VSNI 66V/1.86`, `TST` → `TST0`.
7. **Set-up commands**, one at a time, each the same value the software sent on 12-14: `APT`, `DTC`, `VEL`, and so on.
8. **Check signal:** `RDY`, `SCL=2000`, `TBW`, `E0 78`; 4000 values every 50 µs; `E0`; 0.2 s; `E0 78` again. If
   the bench stops after one scan, look at the `E0` / `E0 78` order first. Run the link sniffer on
   the same cable in parallel (the probe board's CH1/CH2 do it) and compare its timing with the card's.
9. **Data check, before LibreIR's spectra are trusted:** the 12-14 interferograms are noise only (no centreburst),
   both on the wire and in the saved files. So first restore Sally's signal (source, detector, alignment), and
   record one background with the vendor software and the sniffer together. Confirm that the wire values, co-added,
   give the saved interferogram: scale, sign, start point, and two points per fringe. Then measure the same sample
   with LibreIR and with the vendor software, and compare the spectra.
10. **Long runs:** 100 scans at `VEL=6` and at `VEL=4`; no lost or late acknowledgements (the bench would stall),
    no ring overflow.

## Ground

Use one ground path only: the cable's ground pins to the adapter's GND, and nothing to the connector shell or the
flange. On 12-14 a second ground path through Sally's chassis shorted the board's 3.3 V when a ground wire sat on
the wrong rail. Beep every ground wire to the Pico's GND before the cable goes on. If the laptop's ground causes
trouble (noise, resets), add the USB isolator.
