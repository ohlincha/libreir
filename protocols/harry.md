# Harry (SN 356): the protocol

Recorded on 2026-12-01 by mirroring the switch port between the bench and the vendor software's PC (listen only; nothing was
installed on either). **Seen** = in the recording; **inferred** = worked out, not seen directly. **Emulated** = what
The vendor software 7.0 sent to LibreIR's emulated bench (`LibreIRCLI emulate`, 2026-12-02, the vendor software in a VM, no hardware): the vendor software's
side of the protocol for controls the recording did not cover; the bench's answers to these are not known.

## Link

- The bench runs a web server ("MicroWeb/1.0") at 10.10.0.1:80; the vendor software (PC at 10.10.0.100) talks plain HTTP. The
  bench answers HTTP/1.0 and closes the connection after each answer. Seen.
- The vendor software sends `GET` with `Host`, `Accept`, `User-Agent` (Internet Explorer 6), `Connection: Keep-Alive`,
  `Cache-Control: no-cache`. LibreIR sends the same request lines with its own User-Agent.

## Connect (seen, in this order)

1. `/opuslinks.htm`: a links page; its title has the model name and `SN_356`.
2. `/cfg.htm?UTC=<unix seconds>&TIZ=<offset from UTC, s>&DAL=0&IAM=DCG9YQ4J`. IAM is the PC's computer name
   (emulated: another PC sent its own name, `-` as `%2d`). The page lists, per setting, the codes the bench
   accepts with their names (sources, apertures, detectors, filters, velocities, ...); the vendor software fills its dropdowns from
   it (emulated).
3. `/msg.htm` ("No error"), `/opt_comp.htm` (beam path components), `/diag.htm` (Scanner, Detectors, HeNe Laser,
   IR Source, Automation Units, Instrument Ready: OK each)
4. `/cmd.htm?WRK=8&UNI=ITC%3d1`
5. then `/stat.htm` about every 2.3 s.

LibreIR 0.7.0 reads `/msg.htm` and `/diag.htm` again (nothing else) when the operator asks for the diagnostics again
(the page's own Refresh reloads it the same way). Seen on Harry: every result "OK" (cell colour #8FBC8F) and the
message `NOERR` "No error"; the bench's other results and messages have not been seen. The `diag_<function>.htm`
detail pages were never seen requested and are not read.

## Status: `stat.htm` (seen)

An HTML table; each value cell has an ID:

| ID | Meaning |
|---|---|
| MSTCO | state: IDL idle, SET setting up, SCN scanning, SFW, BSY |
| SCAN, SRSC, SRTI | scans done, scans left, time left (s) |
| DAFI | the result file of the last measurement (`w<N>.0`; previews `a<N>.0`) |
| IMDAFI | intermediate files during averaging (`d<N>.0`) |
| NERR | an error counter (336, 338 after an Abort, 339 ...) |
| PRESIC, PRESSM | pressure in the bench (interferometer) and the sample room, hPa ("0" = below the display) |
| STPRESIC, STPRESSM | 1 vented, 2 evacuated; +0x100 while changing (257 venting, 258 evacuating) |
| STFLAPS | 1 open (bench and sample room joined), 0 closed |

## Measure (seen)

`/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=1&BMS=1`
`&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000&PHR=32.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1`
`&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=0&FSS=0&TSR=256&GNS=1&REP=1&DDM=0&DLR=0`

- The bench answers `Call stat.htm`; the vendor software polls `stat.htm` until idle with a new DAFI, then gets that file.
- Background and sample requests differ only in `DDM` (capture of 2026-12-01, 12 measurements): the vendor software sends
  `DDM=0` for a background and gets only the result `w<N>.0`; `DDM=1` for a sample and then fetches progress
  files `d<N>.0` during the run (one per ~2 scans: 4 for NSS 10, 9 for NSS 20), then `w<N>.0`. Seen. Before a
  sample the vendor software also stops its live preview with `WRK=8&BRK=2` (not BRK=1).
- Values seen: RES 4 and 2 (cm-1), NSS 10 and 20 (1 for the preview), APT 0x1F40 (8 mm) and 0x0FA0 (4 mm). SRC 103
  = MIR source, BMS 1 = KBr, DTC 0x4020 = RT-DLaTGS, VEL 10.0 (kHz): one optical set-up only. DDM: see above
  (LibreIR 0.2 sent 0 for both and fetched only the result; this worked on Harry, 2026-12-02. 0.3 sends DDM=1 for
  samples when its live view is on, as the vendor software does).
- Preview (live): `WRK=3` with NSS=1, repeated; results `a<N>.0`. Seen. LibreIR 0.3 uses the vendor software 6.5's Check Signal form
  of it (below), not this one.
- The bench answers a measure or preview with a short page that refreshes to stat.htm and says "Call stat.htm".
  DAFI (and IMDAFI) stay in stat.htm only until that file has been fetched; MSTCO is SFW while a progress file is
  ready. Seen.
- Progress files (`d<N>.0`): block 0x500807 holds a 32-byte header, the interferogram and a 152-byte trailer
  (scans so far, file number, points, forward/backward scans, laser wavenumber, min/max, peak position, start and
  current time); then 0x500817 (data parameters) and 0x30 (acquisition); no instrument block. Seen. The
  interferogram is the average so far (CSF 1), where the result file holds the sum (CSF 0.2 at 10 scans); preview
  files (`a<N>.0`) likewise: one sweep, CSF 1, PKA = the peak in ADC counts. Seen.

## The measure request's parameters (emulated unless marked seen)

Changing a setting in the vendor software sends nothing; every setting travels in the `WRK=1` (measure) or `WRK=3` (preview)
request. A background and a sample differ only in DDM and in the gain/preamp (each has its own).

| Parameter | Vendor software control | Values |
|---|---|---|
| RES | resolution | cm-1, 6 decimals (4 and 2 seen) |
| NSS | scans | count (10, 20 seen) |
| SOT, MIN | scan time in minutes | SOT=1 and MIN=<minutes> instead of NSS (SOT=0: scans) |
| SRC | source | 103 MIR (seen), 101 MIR left position, 200 right input, 0 off (codes from cfg.htm) |
| OPF | optical filter | 1 open (seen), 2..6 filters (3 sent for the second filter) |
| APT | aperture | hex of µm: 0x1F40 8 mm, 0x0FA0 4 mm (seen), 0x07D0 2 mm |
| DTC | detector | 0x4020 RT-DLaTGS (seen), 0x4040 LN-MCT (pos. 2), 0x4000 LN-MCT 2x2 mm |
| BMS | beamsplitter | 1 KBr (the only one Harry lists) |
| VEL | scanner velocity, kHz | 10.0 (seen), 20.0 |
| GNS | signal gain | 1 (seen), -1 automatic, 2, 4, 8, 16 |
| PGN | preamp gain | 3 Ref (seen), 0 A, 1 B, 2 C |
| DLY | delay after a device change, s | 0 (seen), 2 |
| DEL | delay before the measurement, s | 0 (seen), 3 |
| RDX | wait for "bench ready" conditions | 0 (seen), 16 vacuum ready (cfg: 2 detector cooled, 8 sample temperature) |
| SON | external trigger | 0 off (seen), 4 trigger the measurement (cfg: 1 on, 8 trigger a sequence) |
| HPF | high-pass filter | 1 on (seen), 0 open |
| LPF | low-pass filter, kHz | 10.0 (seen), 40.0; the vendor software's "automatic" sent 10.0 |
| HFW, LFW | wanted high/low wavenumber limit | 8000 / 0 (seen), 7000 / 500 |
| AQM | acquisition mode | DD double-sided forward-backward (seen), SD single-sided forward-backward, DN double-sided, SN single-sided |
| CMA | The vendor software's "correlation mode" (scan checks) | 0 off (seen), 8 velocity, 44 "on" (4+8+32), 512 "gate scans CTR" (the vendor software 6.5); bits from cfg.htm |
| PHR | phase resolution, cm-1 | 32 (seen), 16 |
| DDM | progress files | 1 for a sample when the vendor software shows the measurement while it runs, else 0 |
| REP, DLR | repeated measurements | REP counts down n..1 (one WRK=1 per repeat), DLR = delay between them, s |
| CNM, SNM, SFM | operator, sample name, sample form | URL-encoded text |
| FSS | full scan (Check Signal) | 0 (seen), 1 |

Not sent at all: phase correction mode, apodization, zero filling (the FT is done on the PC). Always the same so far:
AMD=7, UWN=1, COR=1, LCL=0, LCH=32768, CHN=1 (sample compartment), TSR=256; ITC=1 from the vendor software on Harry, 0 from the vendor software 7.0.

The vendor software 7.0's Check Signal is a `WRK=3` loop with its own settings (NSS=1, RES≈14.2, AQM sent as `0x4e44` = "DN" as
two bytes, HFW = laser wavenumber − 10, LFW=10, COR=0). Its Auto Align adds `IM0=`/`IM1=` (alignment motor
steps, inferred) to that request. Leaving it sends `WRK=8&BRK=1` then `WRK=8&ABP=-1`; after "Save peak position"
`WRK=8&ABP=<position>`; "Full scan" sends FSS=1 and `WRK=8&ABP=-<position>`. Emulated.
- Durations: 8.41 s for 10 scans at 4 cm-1 (DUR in the files); 2 cm-1 about twice as long.

## Stop and Abort (seen)

- **Stop** = `/cmd.htm?WRK=8&BRK=2`.
- **Abort** = `/cmd.htm?WRK=8&BRK=1`: the bench answers with its menu page instead of `Call stat.htm`; the vendor software retried
  ~8/s for 60 s and then crashed (09:02, 2026-12-01). **LibreIR never sends BRK=1.**
- The vendor software 7.0 (emulated) sends the same two: Stop Measurement = BRK=2, Abort = BRK=1; it also sends BRK=1 when leaving
  Check Signal.

## Vacuum (seen)

`/cmd.htm?WRK=8&UNI=VAC%3d<n>`: 1 evacuate bench, 2 vent bench, 4 evacuate sample room, 5 vent sample room. The bench
answers with its menu page. Emulated: the vendor software 7.0's buttons send the same codes in every combination of states
(VAC=1 also with the sample room vented, VAC=4 also with the bench vented); it never sent 3 (cfg.htm: evacuate
the interferometer compartment only). Recorded times: vent sample room ~25 s (to 1010 hPa), evacuate it ~35 s; vent bench ~42 s,
evacuate it ~110 s (to ~8 hPa, then on towards 0). With the flaps open the sample room follows the bench.

## Result files (seen)

`w<N>.0` (and `a`, `d`) are spectrometer files (magic 0x0a0afefe): the interferogram (block 0x0807) and its parameters. The
bench computes nothing: the spectrum is made on the PC. How (checked against 7 files the vendor software saved: LibreIR matches
The vendor software's single channel to 5.6e-5 RMS of its maximum, 4e-4 at worst):

- AQM=DD: a forward and a backward sweep, concatenated (14 730 points each at 4 cm-1, 28 950 at 2 cm-1).
- Each sweep: Blackman-Harris 3-term over the whole sweep, zero-filled to the next power of two (16 384 / 32 768),
  rotated so the largest point (ZPD) is first, FFT, magnitude (single-sided sweeps in LibreIR: Mertz phase correction); the sweeps averaged.
- Sample spacing half a laser fringe: point k is at k × 2 × LWN / N cm-1 (LWN = 15 799.797586 cm-1, block 0x20).
- Units: the interferogram times its CSF (0.2 at 10 scans, 0.1 at 20), the sum of the sweeps × 0.0625.
- Range: the vendor software's 400–4000 cm-1 gives the grid points from floor(400/d) to floor(4000/d) − 1 (399.24–3996.24 at 4 cm-1).
- Absorbance = −log10(sample / background), exactly as the vendor software's block 0x100f.
- The bench's own FT block in w-files (BX, PW, LFQ 50, HFQ 262) is its preview set-up, not the vendor software's processing.

## Components (`opt_comp.htm`, seen)

The bench's beam-path definition lists 60 entries (name, type, address). Some addresses appear twice with different
types (e.g. 0x4020 as MCT and as DTGS), so the list holds alternatives, not only what is fitted. Settings the vendor software sends
are these addresses: DTC=0x4020 = "Detector 1" (DTGS, used), 0x4040 "Detector 2" (DTGS or MCT), 0x4240 external
detector, 0x4300 bolometer; sources Globar and tungsten lamp (0x5020/0x5000, swapped between entries), external
sources (SRC_200, SRC_201); SRC=103 in requests is a separate code (MIR). Also an aperture wheel, a filter wheel (OPF),
channel mirrors (CHN_3, CHN_4), ports IN 1-2 and OUT 1-5. Other pages: `rep.htm` (report), `DCntrl01.htm` (option
window), `datafile.htm` (result files); the vendor software was not seen to request them.

## Other commands (emulated; LibreIR must not send these)

- Direct command entry: `NAME=value` goes out as `/cmd.htm?WRK=8&UNI=NAME%3dvalue` (the connect's `UNI=ITC%3d1`
  and the vacuum commands have this form).
- Service operations: `/cmd.htm?WRK=8&UNI=DIAG` (repeat the diagnostics) and `UNI=DIAG%20RESET%20<part>` with
  LASER%20DROPOUTS, LASER%20CHANGED, SOURCE, ALL%20MOTORS, APT, CHN, DTC, SRC, OPF, POL, SNR, FLP (motor tables).
- Pages: `/DCntrl01.htm` (the vendor software's control panel), `/diag_<function>.htm` (the links in diag.htm); their content
  has not been recorded.
- The vendor software sends nothing when it exits.

## The vendor software 6.5 (emulated)

The vendor software 6.5 (the version on Harry's PC) against the same emulator, 2026-12-02 (VM, no hardware), compared with the vendor software 7.0:

- Same requests and the same parameters in the same order: the connect pages, `WRK=1` (38 parameters, the order of
  the measure line above), the vacuum codes (VAC=1, 2, 4, 5), Stop = `BRK=2`, Abort = `BRK=1`, Check Signal's own
  `WRK=3` set-up (RES≈14.2, AQM `0x4e44`, NSS=1), Full scan (FSS=1, `ABP=-<position>`) and Auto Align (`IM0=`/`IM1=`
  right after AMD). ITC=0 in `WRK=1` as from the vendor software 7.0, so Harry's ITC=1 probably follows the bench's state, not
  the version.
- Differences: `WRK=8&UNI=ITC%3d1` only on the connect when the vendor software starts, not when the bench is reconnected from
  Optic Setup; `stat.htm` polled every ~2.35 s (as on Harry) instead of ~2.07 s; Check Signal's `WRK=3` has COR=1
  (7.0: 0) and keeps LCL/LCH; leaving Check Signal sends only `WRK=8&ABP=-1` (7.0 sent `BRK=1` first).
- New value: CMA=512 = correlation mode "Gate scans CTR". Also seen: OPF=2 (polystyrene filter), RDX=8 (sample
  temperature stable), GNS=4, VEL=20.0 (all names as with 7.0).
- Abort (`BRK=1`, sent twice) did not crash the vendor software 6.5 against the emulator, which stops at once; the crash on Harry
  came from the real bench's answer.

## What LibreIR 0.3 sends (untested on the bench)

- `WRK=1`: every parameter as above, in the vendor software's order, with LibreIR's fixed head from Harry's capture
  (`ITC=1&CNM=Administrator&SNM=&SFM=`). Values: list parameters (SRC, OPF, APT, DTC, BMS, VEL, LPF, HPF, PGN, GNS,
  SON) only from Harry's cfg.htm lists (and within the connected bench's lists); AQM only DD, SD, DN; CMA only 0, 8,
  44, 512; RDX 0, 2, 8, 16; RES 4 and 2; PHR 16 and 32. Checked character for character against the requests the vendor software
  6.5 and 7.0 sent for the same settings (`tests/test_requests.cpp`). SOT=1&MIN and REP>1 were seen from the vendor software 7.0
  only (6.5 sends the same 38 parameters in the same order otherwise).
- Background and sample: each its own GNS and PGN; DDM=1 for samples with the live view on, then each `d<N>.0`
  is fetched when IMDAFI names it. Repeats: REP=n..1, one request after each result (the vendor software 7.0 sent the next one
  0.1 s after fetching the result; the delay DLR is left to the bench).
- Check Signal: the vendor software 6.5's `WRK=3` form (RES=14.217618, AQM=0x4e44, HFW=15789.797586, LFW=10, NSS=1, TSR=0,
  COR=1, GNS=1, LCL/LCH, no DDM), with the experiment's SRC, LPF, HPF, BMS, APT, DTC, VEL, PHR, OPF and the
  background's PGN (inferred: APT, HPF and PHR followed the experiment in the 6.5 run; the others were the same in
  both); DLY, DEL, SON, RDX, CMA 0. Each preview waits for its `a<N>.0`; leaving sends only `WRK=8&ABP=-1`.
- Stop (`BRK=2`) during a measurement: LibreIR keeps polling up to 15 s and takes a new `w<N>.0` if the bench
  lists one (what the vendor software's Stop does with the scans so far; the bench's real answer is not recorded), else reports
  "stopped". Abort (`BRK=1`): only on the operator's explicit Abort, sent once, nothing kept.
- Not sent: Auto Align (`IM0=`/`IM1=`), Full scan (`FSS=1`, `ABP=-<position>`), Save peak position (`ABP=<n>`),
  `VAC=3`, service and direct commands, the control panel and diagnostics pages.

The emulator (0.3): Stop ends a measurement with the scans so far as its result; a new measurement drops an earlier
result that was never fetched (the vendor software 6.5 had been handed a stale file); progress and preview files hold the average
(CSF 1) as Harry's do; VEL, SOT/MIN and DEL change the run's timing; cfg.htm lists Harry's choices (no owner data).

## Not known yet

- What AMD, UWN, COR, ITC, LCL/LCH and TSR mean; the bench's answers to the emulated-only commands above; what a
  Stop (BRK=2) during a `WRK=1` measurement returns.
- The bench's reaction to requests the vendor software never sent (LibreIR sends none: `harry::checkRequest`).
