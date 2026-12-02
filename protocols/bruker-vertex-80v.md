# Bruker VERTEX 80v (SN 356, "Harry"): the protocol

Recorded on 2026-12-01 by mirroring the switch port between the bench and the OPUS PC (listen only; nothing was
installed on either). **Seen** = in the recording; **inferred** = worked out, not seen directly.

## Link

- The bench runs a web server ("MicroWeb/1.0") at 10.10.0.1:80; OPUS (PC at 10.10.0.100) talks plain HTTP. The
  bench answers HTTP/1.0 and closes the connection after each answer. Seen.
- OPUS sends `GET` with `Host`, `Accept`, `User-Agent` (Internet Explorer 6), `Connection: Keep-Alive`,
  `Cache-Control: no-cache`. LibreIR sends the same request lines with its own User-Agent.

## Connect (seen, in this order)

1. `/opuslinks.htm`: a links page; its title has `VERTEX 80V SN_356`.
2. `/cfg.htm?UTC=<unix seconds>&TIZ=<offset from UTC, s>&DAL=0&IAM=DCG9YQ4J`
3. `/msg.htm` ("No error"), `/opt_comp.htm` (beam path components), `/diag.htm` (Scanner, Detectors, HeNe Laser,
   IR Source, Automation Units, Instrument Ready: OK each)
4. `/cmd.htm?WRK=8&UNI=ITC%3d1`
5. then `/stat.htm` about every 2.3 s.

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

- The bench answers `Call stat.htm`; OPUS polls `stat.htm` until idle with a new DAFI, then gets that file.
- Background and sample requests differ only in `DDM` (capture of 2026-12-01, 12 measurements): OPUS sends
  `DDM=0` for a background and gets only the result `w<N>.0`; `DDM=1` for a sample and then fetches progress
  files `d<N>.0` during the run (one per ~2 scans: 4 for NSS 10, 9 for NSS 20), then `w<N>.0`. Seen. Before a
  sample OPUS also stops its live preview with `WRK=8&BRK=2` (not BRK=1).
- Values seen: RES 4 and 2 (cm-1), NSS 10 and 20 (1 for the preview), APT 0x1F40 (8 mm) and 0x0FA0 (4 mm). SRC 103
  = MIR source, BMS 1 = KBr, DTC 0x4020 = RT-DLaTGS, VEL 10.0 (kHz): one optical set-up only. DDM: see above
  (LibreIR sends 0 for both and fetches only the result; this worked on Harry, 2026-12-02).
- Preview (live): `WRK=3` with NSS=1, repeated; results `a<N>.0`. Seen; LibreIR does not use it yet.
- Durations: 8.41 s for 10 scans at 4 cm-1 (DUR in the files); 2 cm-1 about twice as long.

## Stop and Abort (seen)

- **Stop** = `/cmd.htm?WRK=8&BRK=2`.
- **Abort** = `/cmd.htm?WRK=8&BRK=1`: the bench answers with its menu page instead of `Call stat.htm`; OPUS retried
  ~8/s for 60 s and then crashed (09:02, 2026-12-01). **LibreIR never sends BRK=1.**

## Vacuum (seen)

`/cmd.htm?WRK=8&UNI=VAC%3d<n>`: 1 evacuate bench, 2 vent bench, 4 evacuate sample room, 5 vent sample room. The bench
answers with its menu page. Recorded times: vent sample room ~25 s (to 1010 hPa), evacuate it ~35 s; vent bench ~42 s,
evacuate it ~110 s (to ~8 hPa, then on towards 0). With the flaps open the sample room follows the bench.

## Result files (seen)

`w<N>.0` (and `a`, `d`) are OPUS files (magic 0x0a0afefe): the interferogram (block 0x0807) and its parameters. The
bench computes nothing: the spectrum is made on the PC. How (checked against 7 files OPUS saved: LibreIR matches
OPUS's single channel to 5.6e-5 RMS of its maximum, 4e-4 at worst):

- AQM=DD: a forward and a backward sweep, concatenated (14 730 points each at 4 cm-1, 28 950 at 2 cm-1).
- Each sweep: Blackman-Harris 3-term over the whole sweep, zero-filled to the next power of two (16 384 / 32 768),
  rotated so the largest point (ZPD) is first, FFT, magnitude; the sweeps averaged.
- Sample spacing half a laser fringe: point k is at k × 2 × LWN / N cm-1 (LWN = 15 799.797586 cm-1, block 0x20).
- Units: the interferogram times its CSF (0.2 at 10 scans, 0.1 at 20), the sum of the sweeps × 0.0625.
- Range: OPUS's 400–4000 cm-1 gives the grid points from floor(400/d) to floor(4000/d) − 1 (399.24–3996.24 at 4 cm-1).
- Absorbance = −log10(sample / background), exactly as OPUS's block 0x100f.
- The bench's own FT block in w-files (BX, PW, LFQ 50, HFQ 262) is its preview set-up, not OPUS's processing.

## Components (`opt_comp.htm`, seen)

The bench's beam-path definition lists 60 entries (name, type, address). Some addresses appear twice with different
types (e.g. 0x4020 as MCT and as DTGS), so the list holds alternatives, not only what is fitted. Settings OPUS sends
are these addresses: DTC=0x4020 = "Detector 1" (DTGS, used), 0x4040 "Detector 2" (DTGS or MCT), 0x4240 external
detector, 0x4300 bolometer; sources Globar and tungsten lamp (0x5020/0x5000, swapped between entries), external
sources (SRC_200, SRC_201); SRC=103 in requests is a separate code (MIR). Also an aperture wheel, a filter wheel (OPF),
channel mirrors (CHN_3, CHN_4), ports IN 1-2 and OUT 1-5. Other pages: `rep.htm` (report), `DCntrl01.htm` (option
window), `datafile.htm` (result files); OPUS was not seen to request them.

## Not known yet

- Codes for other sources, beamsplitters and detectors; what AMD, UWN, CMA, COR mean (DDM: progress files, above).
- The bench's reaction to requests OPUS never sent (LibreIR sends none: `vertex::checkRequest`).
