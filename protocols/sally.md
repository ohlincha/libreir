# Sally: the protocol

Sally is an older vacuum bench. The PC talks to an interface board over a 4-wire serial link
(two data lines and three control lines: reset, analyse, error). The board runs a program that the PC sends at
connect time; that program, the bench firmware file and the bench's option lists come with the owner's copy of the
vendor software, and LibreIR reads them from there (Instrument files…). LibreIR does not ship them.

Worked out from the vendor software's link library and measurement code, and from the vendor software running in a
virtual machine against a stand-in link library that logs every call (2026-12-08), and from a recording of the vendor
software measuring a background and a sample on Sally itself (2026-12-09). **Seen** = in those logs; **on Sally** = in
that recording; **read** = from the code; **inferred** = worked out. LibreIR itself has not been run on the bench yet.

## Link (read)

- Bytes both ways; each byte acknowledged by the hardware (a standard 10/20 Mbit/s transputer link).
- Control lines as the vendor's link driver numbers them: `0x10` read (bit 0 clear = error), `0x14` written
  (0, 0x40), `7` written (1). Reset before the boot.
- Words are 32-bit little endian. A command is one word (the *tag*) followed by its fixed blocks.

## Boot (read)

1. Size the board memory with the transputer boot-link control bytes: `0` poke (address, word), `1` peek
   (address → word). A test word at `0x800ffffc + n·0x100000` that reads back (and does not appear at
   `0x800ffffc`) means megabyte *n* exists.
2. Send the board program: the first 100 bytes, line `0x14` = 0, then the rest in 10 000-byte pieces. Read line
   `0x10`: bit 0 clear = error.
3. Words `0xaaaaaaaa`, `6`, memory size in bytes, `0xd3` → one word (version). Then `0xdf` → length + text; the
   bench's firmware version follows `EPR VSN`.
4. The firmware file whose header lists that version (header: a count, the versions, the file name, then Intel HEX):
   words `1`, length, the whole file as it is; line `0x14` = 0x40; words `0x64`, `0xd4` → 20 bytes; line `0x14` = 0.
5. If the board asks for it: line `7` = 1, wait 100 ms, word `0x78`. Then `5` and one word.

## Commands (seen unless noted)

| Tag | PC sends after the tag | Board answers |
|---|---|---|
| 0x02 | length, then named parameters: name (4 bytes), type (2, = 0), length (2, = 2), value (4); ends with `END` and 8 zero bytes | — |
| 0x03 | 108 bytes: acquisition (see below) | — |
| 0x04 | 404 bytes: processing (range as doubles at +0x08/+0x10, laser/2 or the laser at +0x20 and +0x30, apodisation at +0x40, FT size at +0x44, centre at +0x48, phase points at +0x50, sample name at +0x84) | — |
| 0x06, 0x12 | one word | — |
| 0x0b | count n | one word; then the PC sends a 152-byte parameter block and n floats |
| 0x6b | length, text (`CHK501=0\r\0`): a text command for the bench | length, text |
| 0x68, 0x6f, 0x79 | — | — |
| 0x66 | — (before a background's blocks) | — |
| 0x67 | — (after a background's gain search) | — |
| 0x7f | — (a background run starts with 0x79, 0x7f; a sample run and the gain search with 0x79, 0x68) | — |
| 0x07 | 48 bytes: the check signal's display (words 0, 0, 447, 262; doubles at +0x18: 1, 4000, −1) | — |
| 0x69 | — (Stop: once, while polling; the board finishes the scan and delivers) | — |
| 0x8d | — (Abort: after each 0xde while polling, until the board is idle) | — |
| 0xc9 | — | one word, one double |
| 0xd3 | — | one word |
| 0xd4 | — | 20 bytes |
| 0xd9 | — | one word: the results waiting, one bit each (on Sally): 0x01 background single channel (0xda), 0x02 interferogram (0xcb), 0x04 sample single channel (0xdb), 0x10 phase (0xcd), 0x20 sample against the background (0xcc) |
| 0xda, 0xcb, 0xdb, 0xcd, 0xcc | — | one word (0: on this processor; else the link to switch to), the 152-byte parameter block, one word, n, n floats |
| 0xca | — | two words: the scans done so far, 0 (polled after 0xde while it reports scanning) |
| 0x7b | — (a background: once the board is idle with nothing waiting; then 0xd9 shows 0x01) | — |
| 0xdc | — | one word: 1 = busy |
| 0xde | — | a count C, then max(C, 1) words (C = 1 on Sally, 4 in the emulator); the first word is the board's state: 0x04 setting up the bench, 0x20 scanning, 0x100/0x40/0x80/0x400/0x800 transforming, 0 idle |
| 0xdf | — | length, text |
| 0xe1 | — | a count, then the messages |

Polling while a run is under way (on Sally): `dc`, `d9`; when a result waits `de`, its tag, `de`, `e1`; else `de`
(`ca` if scanning), `de` (`ca`), `e1` and again. A background: once `dc` = 0 and `d9` = 0, `de`, `7b`, `d9` (= 1), `da`.
A run is over when `dc` = 0 and `d9` = 0 (after `7b` for a background).

Check signal (seen, about every 0.3 s): `de` once, then per cycle `12 6 2 3 4 7 dc e1 6f d4 de e1 79 68 de e1`, poll
`dc`/`d9`, `de`, `da`, `de`. The blocks are the gain search's with acquisition +0x24 = −1 and processing +0x04 = 1024
(interferogram view) or 2048 (spectrum view); the view does not change the display block.

Block 0x04 +0x00 is the result type (`TR`, `AB`), +0x04 the results asked for, by the bits of `d9` (on Sally: 6 for a
background, 54 for a sample; in the virtual machine 32 for a sample; 0 the gain search; 1024/2048 the check signal),
+0x38 the laser used over 15798.0.

Block 0x03 (acquisition; seen): +0x00 3; +0x04 the gain code (as GNS: 0 in the gain search, then the gain used);
+0x08/+0x0c SGP/SGW; +0x10 the points in laser fringes (the points, or half of them with the full laser); +0x14 the
mode word; +0x18 the mode; +0x1c the correlation; +0x20 scans; +0x24 1 (−1 check signal); +0x28 60 (0 in the gain
search); +0x2c the delay between repeats in seconds (double; 60 the default experiment, 0 in Sally's); +0x38 the
points; +0x3c/+0x40 the gain switch's window start and width in points (0 without); +0x44 the gain switch factor
(the set-up file's `GSG` list: 1 off, 8 on); +0x48, +0x54, +0x60 1.

The 152-byte parameter block (read): +0x0c points, +0x20 laser wavenumber, +0x48 first x, +0x50 last x (cm⁻¹),
+0x58 minimum y, +0x60 maximum y, +0x68 scale. The result is a single channel: the board does the FT.

## Named parameters (tag 0x02, seen)

Codes are indices into the bench's option lists (the `[KEY]` sections of the bench's set-up file `<bench>.nta`, or the
plain lists `<bench>.nti`: `VALUES=*!code=name@...`, `*` = offered on this bench, entries without `!` are names added
on the PC). The set-up file also has the laser wavenumber (`[INSTRUMENT] LWN`) and per measurement channel a
calibrated one (`[CALIB] 1=15799.71`): the PC sends laser/2 for the channel in block 0x04 (the whole laser when the
wanted high limit is above laser/2, see below).

| Name | Meaning | Default seen |
|---|---|---|
| APT | aperture (15 = 12 mm, 14 = 10 mm) | 15 |
| CHN | measurement channel (0 closed, 1 front, 5 the microscope) | 1 |
| DTC | detector (0 test signal, 1 DTGS) | 1 |
| LPF | low-pass filter (0 = open) | 0 |
| SRC | source (0 = MIR) | 0 |
| VEL | scanner velocity (6 = 10 kHz) | 6 |
| GNS | signal gain (0 while the automatic gain is found, then the gain chosen) | 0, 7 |
| SGP, SGW | the gain switch's window: start and width in laser fringes (0 without the gain switch) | 0 |
| XAS | 2 full laser (both zero crossings) and in the gain search, 4 half laser (one point per fringe), 6 a third (one point per 1.5 fringes; cable 12-15, high limit 4000) | 4 |
| SAS | the scan start in laser fringes (below) | 7842 |

## A measurement (seen; the vendor software's order)

1. Gain search (automatic gain): `de` `de`, `12`+0, `6`+0, `2` parameters (GNS=0), `3` (2000 points, 1 scan),
   `4` (full range, FT size 4096), `dc`, `e1`, `6f`, `d4`, `e1`, `79`, `68`, `e1`, `dc`, `de`, `c9` (the signal), `de`.
2. The run: `12`, `6`, (`66` for a background), `2` (the gain found), `3`, `4`, `dc`, `e1`, `6f`, `d4`, `de`, `e1`,
   `79`, `68` (`7f` for a background), `de`, `e1`, then poll as above and read each result `d9` names.

Both start with `de` `de`; a background's gain search ends with `67` before its last `de`, and a background with a fixed gain (no search) starts `de` `67` `de`. At connect, after the boot:
`d3`, `df`, `6b` (`CHK501=0`), `e1`.

Acquisition modes (two letters at acquisition +0x18; S/D = single/double sided, N/F/D = normal, fast return,
forward-backward; SN, DN, SF, SD, DD, DF): +0x14 = 4 (N), 1 (F), 3 (D). The gain search uses the same mode, except
that the forward-backward modes search single sided (SN). Correlation: acquisition +0x1c = NO, LO (around peak, low),
HI (around peak, high), FUL (full interferogram).

Geometry (seen in the virtual machine with lasers 15799.71 and 15798, resolutions 0.25 to 32, phase resolutions 32 to
256, single and double sided). The experiment's wanted high limit (HFW) picks the sampling: up to laser/2 one point per
laser fringe (k = 1: processing +0x20/+0x30 = L/2, XAS 4); above laser/2 both zero crossings (k = 2: the laser itself,
XAS 2). With L' = k L, resolution r, phase resolution p: n = 0.9 L' / r; phase points P = floor(1.8 L' / p) (processing
+0x50), phase FT size the power of two at or above P (+0x54). Single sided: points = floor(n) + P/2 rounded down to
even, centre (processing +0x48) floor(P/2); double sided: points = 2 floor(n), centre floor(n). The centre is sent
negative with phase correction ML (the default experiment) and positive with MLP (Sally's experiments); +0x4c stays
`ML`. FT size (+0x44): the power of two (at least 1024) at or above 2 floor(n). Acquisition +0x38 = points, +0x10 =
points / k. Let b = 0.9 L' / p single sided, n double sided (the points before the centre): SAS = (k (ABP + 1)/2 − b)
rounded down to even, divided by k (7954 − 3554.9 → 4398; 8097 − 3554.55 → 4542; full laser 15908 − 7109.87 → 8798 →
4399). Gain switch on (experiment GSG, window GSW points): window start w = (b − GSW/2) rounded down to even; if
that is below 2 the window starts at 2 and keeps its end (444.3 − 500 → −56: 2, 942 wide). Acquisition +0x3c = w,
+0x40 = the width, SGP = w / k, SGW = width / k (seen: 6934/350 → 3467/175, 3254/600 at half laser). The gain search keeps 2000 points, centre −2000, SAS (ABP + 1)/2 − 1001, XAS 2, LPF 0, no gain switch, and the
whole laser in the processing block.

## Link adapter (LibreIR)

LibreIR talks to the link through a USB link adapter (a microcontroller board with the link and the three control
lines, level-shifted to the bench's 5 V), not through the PC's old interface card. Frames over its USB serial port:
see `src/core/sallylink.h`. Firmware: `firmware/link-adapter` (Pico or Pico 2, PIO link at 10 or 20 Mbit/s,
loopback self-test); its pins and speed are a first guess until the logic-analyser recording.
The recording (2026-12-14, *On the wire* below) shows that the cable to the bench carries text commands and raw
detector values, not this protocol: the board is on the PC's card. The adapter must be redesigned to speak the
cable's protocol, with LibreIR doing the board's work.

## Board answers in detail (board program run in an emulator, 2026-12-09)

- `d3` answers the fixed word `ab98984b` once the board program runs; LibreIR stops with a clear message otherwise.
- `d9` is a status word (result slot status combined with flags), not a count. It can be non-zero while `da` still
  returns no points, so a result counts as ready only when `da` gives n > 0; otherwise polling goes on.
- `da` with no result: 164 zero bytes (link word 0, 152-byte header, word 0, n = 0).
- `de`: 4, then 4 words. `d4`: 5 words. `c9`: a word and a double. Tags 02/03/04/06/07/12/68/69/6f/79/8d have no answer.
- `e1`: the number of new messages (the board keeps up to 128), then per message a length word (even, at most 84) and
  the text padded with spaces. Bench faults arrive as texts (no pressure, laser missing, scanner off, beamsplitter not
  in position, optics power failure, adjust mode ...), as do acquisition faults (ADC overflow, missed starting point,
  data overrun, resolution too high, timeout). LibreIR logs each with plain advice and maps it to a part and a
  level for the status dot (`src/core/health.cpp`: red when it stops measurements, else yellow; texts not known
  yellow, shown as read). Diagnostics' Check again sends only `e1`.
- Tag 06 with the value 1 makes the board answer the bench's text queries itself (a built-in bench stand-in); the
  original software sends 0. Scan data still need the bench.
- The pump/pressure and amplifier readings are only read by a diagnostics tag (0x11) that the original software was
  not seen to send; nothing switches a pump. A sample-changer position is the named parameter `SNR` in the 0x02 block.

## Sample changer (recorded in the VM, 2026-12-09)

- Present when the set-up file's `[SNR]` list is enabled; its starred entries are the positions offered
  (0 = "Background Position", then 1 ...; Sally's file stars 0-15).
- The only change on the link: one more named parameter `SNR` (type 2, integer) after `SAS` in the 0x02 block of
  every round (gain search and measurement); the block grows by 12 bytes. A sample sends the sample position, a
  background the background position. No move, home or status tag; the bench moves the changer itself.
- Experiment files keep the positions as `SPO` (sample) and `RPO` (background), as text.

## Values from the set-up file (VM with Sally's own set-up file, 2026-12-09)

- The scan start (`SAS`) follows the set-up file's interferogram peak position `[INSTRUMENT] ABP`: the base is
  (ABP + 1) / 2 (15907 -> 7954, Sally's 16193 -> 8097); the gain search and check signal use base - 1001 (6953, 7096).
- The laser wavenumber in the processing block is the channel's `[CALIB]` value when present, else `LWN`.
- Check signal sends `SNR` = the sample position. Leaving it, the original software sends 0x69 after each `de` until the
  cycle ends; LibreIR finishes the cycle and sends nothing more.
- The optics set-up pages (interferometer, export, service, bench log) send nothing on the link when saved; the
  service pages' motor-table updates were not run.
- Emulated board with a stand-in bench: `d9` reads 0 while scanning and 2 when done; Stop (0x69) before the first scan
  finishes gives `d9` = 2 with an empty `da`. `c9`'s double is the largest signed sample over full scale (not the
  absolute value). The `da` header is the 152-byte block the PC sent with tag 0x0b, echoed back.

## On Sally (recording of the vendor software, 2026-12-09)

A background and a sample (Sally's own experiment: double sided forward-backward, 4 cm⁻¹, phase resolution 32,
8 scans, 4000–400 cm⁻¹, wanted high limit 8000, absorbance, fixed gain ×8, low pass 16 kHz, gain switch on with a
350-point window, phase correction MLP). The same set-up file and experiment in the virtual machine give the same
0x02/0x03/0x04 blocks byte for byte. What it added:

- Results by bit (table above). Background: `cb` (interferogram, 28 436 points = forward and backward), then after `7b`
  `da` (single channel, 1868 points 3999.6–399.2 cm⁻¹). Sample: `cb`, `cd` (phase, 1024 points), `db` (single channel),
  `cc` (absorbance, clipped to −1.9…6). All floats; the 152-byte header gives points (+0x0c), laser (+0x20), first and
  last x (+0x48, +0x50), minimum and maximum (+0x58, +0x60).
- Timing: the bench took about 40 s to set itself up for the background (state 0x04; every named parameter goes to the
  bench as text, `CHN=1` … `SNR=0`, each answered `STA 00`), then about 0.85 s a scan; the sample about 9 s in all.
  The transform takes about 3 s after the last scan.
- `e1` passes on the whole bench dialogue (`VSN` → `STA 00 ANS VSNI 66V/1.86`, `TST` → `TST0`, `RDY` → `RDY1`, `LSO0`,
  `SCL=2000`, `TBW`). LibreIR keeps those in the traffic log; only fault texts reach the operator.
- The wanted high limit 8000 is above laser/2 (7899): the full laser (geometry above): 14 218 points, FT size 16384,
  phase points 1777. The gain switch gives SGP/SGW 3467/175 and +0x44 = 8; the fixed gain ×8 gives GNS 3 and
  acquisition +0x04 = 3. A background with a fixed gain starts `de 67 de`.
- Not recorded: the start of the background's gain search (the recorder attached during it), Stop and Abort on the bench.

## On the wire (logic analyser on Sally's cable, 2026-12-14)

A passive tap on the 9-pin cable between the PC's interface card and the bench, sampled at 100 MHz, with the
vendor software running and a recording of the card's traffic on the PC at the same time (Sally's clock ~8 min 20 s
ahead of the analyser's). Listen only.

**The cable does not carry the board protocol above.** No tag words, no board program and no polling appear on it.
It carries the bench's text dialogue (the texts the board passes on in `e1`) and the raw detector values. So the
board program runs on the PC's interface card, and the bench end speaks text (inferred). This changes the link
adapter (below): to replace the card, LibreIR must do the board's work itself (commands as text, transform from the
raw values).

- Pins: 1 = PC → bench data, 2 = bench → PC data; 3, 4, 6, 7 ground. 5 not driven; 8 ≈ 4.6 V with the bench on;
  9 ≈ 4.7–5 V with the PC on. 5, 8 and 9 did not change during any activity. Levels 0/5 V, idle low.
- Transputer link at 10 Mbit/s: a byte is `1 1 d0…d7 0` (LSB first, 1.1 µs); the acknowledgement on the other line
  is `1 0`. The bench acknowledges PC bytes ~1.5 µs after the stop bit (~8.4 µs for single control bytes); the PC
  acknowledges bench bytes ~7 µs after (in the data stream 0.5 µs after the byte's *start*, an overlapped
  acknowledgement, so the bench can send the next byte straight on). The PC's high bits are short (70–80 ns) with
  ringing spikes of 10–30 ns: drop spikes by time (≤30 ns), not by a sample count. Tested by thinning the 100 MHz
  captures: at 33 MHz every byte still decodes the same (the bench's 3263 in 150 runs, the PC's 66), but an
  acknowledgement merged with a spike can look like a PC byte `00`; these always start 0.45–0.54 µs after a bench
  byte and are dropped by that rule. At 25 MHz the PC's bytes decode wrongly in half the runs: too slow.
- A command: PC `C8`, the text, `0D` (`C8 "TST" 0D`). The bench sends a single `00` when the command is done:
  ~2.2 ms for `VSN`/`TST`, seconds for mechanical ones (`DTC=1` ~20 s, `SNR` 1.6–11 s). The PC answers `A8`
  (~0.2 ms later); then the bench sends `STA` 0D `00` 0D `ANS` 0D reply 0D (`VSN` → `VSNI 66V/1.86`, `TST` →
  `TST0`; `=` commands → `STA` 0D `00` 0D). Bench bytes ~22.7 µs apart.
- Single PC bytes outside a command: `B3` once when the vendor software starts; `E0 78` starts scanning and `E0`
  stops it (link sniffer, 2026-12-14 afternoon, below). Checked with a second, independent decoder over all 57 clean
  captures: every byte decodes with a good stop bit, and no other byte values occur.
- The data stream (pin 2): signed 16-bit little-endian values, the two bytes back to back (1.10 µs start to start),
  one value every 50.0 µs at `VEL` 10 kHz (100.2 µs at 5 kHz), i.e. two values per laser fringe; in measurements and
  check signal alike. About 30 windows of 4–12 ms held only −91…+71, with the level shifting by up to ±70 from window
  to window (interferogram wings; no centreburst caught).
- The end of a scan: the stream stops; ~140 µs after the last value the PC sends `E0`, or `E0 78` when it wants
  more scans (below).
- A measurement: `TST`; 31 ms later `SNR=` the sample position; `SCL=…`; the stream with `E0` after each scan;
  `SCL=2000` after the last scan. The scan count is not sent: only the length of the stream differs. Resolution
  and velocity changes go out (`SAS`, `SCL`, `VEL`) with the next measurement. The first use after start sends
  `VSN` and the whole set-up (`APT`, `CHN`, `DTC`, `LPF`, `SRC`, `VEL`, `GNS`, `SGP`, `SGW`, `XAS`, `SAS`, `SNR`,
  `SCM`, `SCL`), each answered once its action is done.
- Not captured: a whole `=` command on the wire (only the ends), a centreburst (the 4 ms windows held only small
  values). Two gaps leave the "board on the card" reading inferred, not proven: (1) at software start the analyser,
  armed beforehand, saw `B3` and then nothing for 4 ms; it re-armed within 1–2 s and saw nothing until `VSN`, while
  the PC's recording shows the board program going to the card at that moment. A download hiding in those 4 ms–2 s
  is unlikely but not excluded. (2) The bench's power-up was not recorded (the bench may load something from the
  card then; `VSNI 66V/1.86` suggests firmware in ROM). One capture settles both: the analyser armed on pin 1 at
  bench power-on with the software closed.

## Whole session with the link sniffer (2026-12-14 afternoon)

The link sniffer (`firmware/link-sniffer`) on the same tap recorded 16 minutes without a gap: the software's start,
Check Signal, and backgrounds and samples at several settings. No byte was lost or broken.

- **Power-on and software start load nothing into the bench.** With the software closed, bench power-on gives one
  acknowledgement on pin 2 and nothing else. The software's start sends `B3`; `88` → `1` 0D; `D8` → `D8`; `E0`;
  `B0` → `TC VSN 1.86` 0D 0D; then `CHK501=0` → `CHK490,22082,1,100,0`.
- **Scans:** after `TBW` the PC sends `E0 78` and the bench starts streaming.
  - Measurement: each `E0 78` brings two scans (forward and back, 2·`SCL` values each). The PC sends the next
    `E0 78` as soon as the second ends. After the last pair it sends `E0` alone, then `LSO` (→ `LSO0`) and `SCL=2000`.
  - Check Signal: each `E0 78` brings one scan (4000 values, `SCL=2000`). The PC sends `E0` ~12 ms after it, and
    `E0 78` again 0.2 s later.
  - The scan count is never sent. Stop and Abort send nothing else: the scans end with `LSO`, `SCL=2000`.
- **Settings seen:** resolution 16 → `SGP=801`, `SAS=7208`, `SCL=1777`; 5 kHz → `VEL=4` (one value every 100 µs),
  10 kHz → `VEL=6`; aperture 6 mm → `APT=10` (8.7 s), normal → `APT=15`; sample gain 16 → `GNS=4` (sent only for
  the sample), 8 → `GNS=3`; changer positions `SNR=0/1/2`. Slow commands' replies come a character every ~6 ms.
- **On the cable 12-15 (link sniffer, 22 runs):** `SNR` is sent only when the position changes. Automatic gain: the
  search (`GNS=0`, `SCM=4`, 2000 fringes, `TBW`, one scan, `E0` twice ~0.1 s apart), then `TST TST` again and the
  run's settings at the gain found (peak 128 at gain 1 → `GNS=7`). High limit 4000: `XAS=6`, values every 1.5 fringes
  (`SGP=3291 SGW=525 SAS=4542 SCL=7107`, 4738 values). Resolution 1 double sided is refused by the vendor software
  too. `E0 E0` follows every run end by 2–3 s (a timer; nothing during idle).
- **No sample, so no signal:** every scan of the day held noise only (|value| < ~140, no centreburst), and so did
  the interferograms the software saved. That is normal here: Sally was set up for diffuse reflectance, with nothing
  in the accessory, so little light reached the detector.
