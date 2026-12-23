# Alfie: the protocol

A small transmission bench in the teaching lab. What is known comes from:

- a measurement started by LibreIR and a recording of its original software, both on 2026-12-23,
- its own pages, saved in a browser on 2026-12-22 (`opuslinks.htm`, `cfg.htm`, `opt_comp.htm`, `diag.htm`, `msg.htm`, `stat.htm`),
- 70 spectra its original software saved in 2018 and 2019 (their parameter blocks),
- Harry's recordings (`harry.md`): the same kind of web server.

**Seen** = in those pages or files. **Inferred** = worked out from them or from Harry. **Unknown** = not known.
The pages and files name the instrument and its owner: they stay private.

## Link and connect

- 10.10.0.1:80, the PC at 10.10.0.100/24. Seen. The same address as Harry: the cable decides which bench answers.
- The heading of every page is `<model> <serial> - <page name>` (Harry's: `<model> SN_<serial> <page name>`). Seen. LibreIR tells
  the two apart by it, before anything else is asked.
- Plain `GET /cfg.htm` (without Harry's query) gives the whole page. Seen (a browser did it).
- **LibreIR's connect reads only** (one exception: an unfinished run, below)**:** `opuslinks.htm`, `cfg.htm`, `msg.htm`, `opt_comp.htm`, `diag.htm`, then `stat.htm` for the status.
  No command, and not Harry's `ITC=1`. It stops if the model's lists are not the ones below, or if the page says that the
  original software is connected from another computer (`OPAC` Yes and `MSTR` not Yes; inferred from their captions).
- **Before the first measurement** of a connection: `cfg.htm?UTC=<s>&TIZ=<s>&DAL=0&IAM=LIBREIR`. It sets the bench's clock and names
  this computer as its owner (`IPOWN`). Seen on Harry in every connect; inferred here. Unless `MSTR` ("Are above addresses
  identical?") is then Yes, nothing is measured.
- **Before every measurement** LibreIR reads `opuslinks.htm` again (still the same model and serial number? a cable may have been
  moved), waits for the state IDL, and holds the request against the bench's own `cfg.htm`.
- The administrator's command line is off for this bench: its command form (`WRK=8&UNI=...`) has not been seen here.
- The pages were saved from a browser, which rewrites the HTML (lower case, quotes). How the server writes it is unknown:
  LibreIR reads both forms.

## Lists (`cfg.htm`, seen)

| Name | Listed | LibreIR |
|---|---|---|
| SRC | 0 off, 101 MIR | both |
| DTC | 65120 (0xFE60) RT-DLaTGS | that one |
| BMS | 1 KBr | that one |
| AQM | DD | that one |
| VEL | 7.5 | that one |
| RES | 2 to 256 | 2, 4, 8, 16, 32 (coarser leaves too few points for a spectrum) |
| CHN | 1 | that one |
| OPF | 0 open, 1 polystyrene, 2 "Poly50" | all |
| PGN | 1 | that one |
| HPF | 0 off, 1 on | both (1 in the saved files) |
| CMA | 4, 8, 32 (bits) | 44 (all three), 0, 8, as Harry's |
| RDX | 2 detector, 8 sample temperature, 32 source, 34 "Ovp" | 42 (all three waits, the default), 34, 32, 8, 2, 0 |
| SON | 0 to 3 | all |
| LWN | 10000 to 15000 | never sent |
| ITC | two stored laser calibrations, 1 and 2 (about 11614 and 11615 cm-1) | 2 |

No aperture (APT), low-pass (LPF), gain (GNS) or vacuum (VAC). The high-pass filter **is** listed.

## Measure

`/cmd.htm?WRK=1&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=101&HPF=1&BMS=1&DTC=0xFE60&VEL=7.5&AQM=DD`
`&HFW=8000.000000&LFW=0.000000&SON=0&PGN=1&OPF=0&CMA=44&COR=0&CHN=1&SOT=0&NSS=32&RDX=42&FSS=0&REP=1`   (16 scans)

**Recorded from the original software on 2026-12-23** (a background and a sample, 16 scans each: the same request). LibreIR sends the same,
with its own `DLY` (0; the original software 5) and the names left empty.

- **`NSS` is twice the scans asked for**: the bench is stopped after the last one wanted (below).
- Against Harry's request it lacks AMD, LPF, APT, PHR, LCL, LCH, GNS, DDM, DLR and TSR.
- `RDX=42` = 2 + 8 + 32: wait for detector, sample temperature and source. Seen as a sum, though the list has only the single bits and 34.
- `ITC=2`: the message "Performance qualification is required" names `ITC=2`, and the saved spectra carry "IT Test 2". On Harry the
  value in `cfg.htm` for its ITC is the laser wavenumber in its files. So ITC picks the calibrated laser wavenumber. Inferred.
- No DDM, so no progress files: no live view. A background and a sample are the same request.
- Stop `BRK=2` and Abort `BRK=1` are listed; Abort only on the operator's explicit Abort.

## Status and result

- `stat.htm`: `MSTCO` state (IDL seen), `SCAN`, `SRSC`, `SRTI`, `NERR` (18, seen while three messages stood in `msg.htm`), `STSO*` probe inputs. Seen.
- **Every scan (one sweep) is a file of its own**, `W<n>.0`, listed as a cell `DAFI` until it is fetched. Seen. One comes about every 0.95 s.
  There are five places: when they are full the bench waits in SCN. After a fetch the place is free (`datafile.htm`: "Free").
- **The order of a run** (recorded): the request; each file as it comes; after the last one wanted `BRK=2`; then one more small file (572 bytes)
  with the settings only, among them the laser wavenumber. One number in between is skipped: its name is taken from `stat.htm`, never computed.
  The bench is idle within 3 s of the Stop. Seen.
- **A run is noted before its request** (model and serial number, in `unfinished-runs.txt` of the data folder) and struck out when the
  bench is idle with no file listed. At the next connection to the same bench, or before the next run, LibreIR first sends Stop if it is
  not idle, fetches what is listed, and says so. This is the only case in which connecting sends a command.
- After any failed request `opuslinks.htm` is read again before anything else is sent: Harry has the same address.
- All the cleaning up after a run has one deadline (60 s).
- Scans listed when Stop is sent count; a single one is a result. Scans missing in the bench's numbers (NSN) are reported.
- LibreIR fetches files left from an earlier run before it starts, and everything still listed at the end.
- The words of the bench's answer to a measure request are unknown: whether it starts decides, not the text.

## Check signal

Recorded from the original software on 2026-12-23. **LibreIR sends the same; on the real bench its own has not run yet.**

`/cmd.htm?WRK=3&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=10.452157&SRC=101&HPF=1&BMS=1&DTC=0xFE60&VEL=7.5&AQM=DD`
`&HFW=11605.305517&LFW=10.000000&SON=0&PGN=1&OPF=0&CMA=0&COR=0&CHN=1&SOT=0&NSS=1&RDX=42&FSS=0&REP=1`

- `HFW` is the stored laser calibration minus 10. SRC, HPF and OPF: LibreIR takes the ones set.
- One preview takes 2.2 s: the request; states BSY, (SET,) SCN; `A<n>.0`, one forward sweep of about 11740 samples, fetched while the bench
  still says SCN; `A<n+1>.0`, the settings (572 bytes); IDL with nothing listed. Then the next request.
- **The end:** `WRK=8&ABP=-1`, always the last command. The original software breaks a sweep off with Abort (`BRK=1`, answered only
  after 5 s) before it; LibreIR never does: it waits for the sweep (about 2 s), and sends Stop (`BRK=2`) only if none comes within 4 s of
  the operator's Stop (a source still warming up) or the bench does not come to rest after an error. How it answers a Stop here: unknown.
- LibreIR sends the end after errors and when the program is closed, too.
- **Full scan** (`FSS=1`, seen once, 36095 samples), followed by `ABP=-999802` (minus the `ABP` of the settings file): not offered. It finds
  the place of the centre again, which has not moved.
- The peak the original software shows is 1.26 times LibreIR's (32768 = the converter's full range), the same factor in three previews.

## Result files

From the saved spectra (seen): LWN = HFL (about 11615 cm-1), so the point spacing follows the laser as on Harry; 16384 transform points
at 4 cm-1 (LibreIR's own grid gives the same wavenumbers); zero path difference at point 5226; 15.9 s for 16 scans.

**A scan file** (seen): block 0x1800007 holds 32-bit integers (`DPF` 3), two interleaved channels of `NPT` (about 21030) values: the infrared
signal at constant time (`RDR` 21600/s), and the time stamp of the last laser fringe (value / 2^28 of a sample; a new fringe changes it by
33000 or more, usually millions; changes up to 16385 are not a fringe). Block 0x1800017: NPT, NSN (the scan's number from 0; even forward, odd backward), date, time. A fringe comes every 2.888 samples.
LibreIR (`src/core/alfiescan.cpp`) takes the signal at every fringe and midway between two, leaves out the turning points, averages the forward and the
backward sweeps apart (aligned by correlation, whole fringes) and writes one ordinary file with two sweeps of 10453 points at 4 cm-1.
Five real scans give the same water lines, to one grid point (1.4 cm-1), as spectra saved by the original software. Other resolutions:
the same share of the path (inferred).
**The laser wavenumber comes from the scans themselves** (`ALW`, their mean; measured by the bench, 11619.63 on 2026-12-23). The settings file's
`LWN` (11615.31) is nominal: with it all bands lay 0.043 % low (polystyrene, and water vapour against HITRAN). Without `ALW`: `LWN`, or the stored
calibration 2 (`cfg.htm`), never Harry's, and the result says so (`ALW` 0 in the file we write).
The original software does the same but keeps the nominal value in its files: it puts the points on the grid of `LWN` (water lines in a background it
saved are right within 0.1 cm-1 with `LWN`). So do we: all spectra have the same points.
The raw scans (the first 300 of a run) are kept in `raw-scans-<time>` of the day's folder (`set raw_scans=false` turns that off).

## Diagnostics

`diag.htm` (seen): Scanner, Detectors, Diode Laser, IR Source, Automation Units, Instrument Ready; OK, or WARNING on yellow (#FFFF60). The saved
spectra carry the same kind of warnings, so the bench measures with them. Its word for a fault is unknown.
`msg.htm` (seen): a table with `ERTI` time, `ECOD` code, `ELVL` level, `ESEN` sender, `ECMD` command, `EMSG` text. Codes seen, with LibreIR's
plain words in `src/core/alfie.cpp` (`message`):

| Code | Reported | For the spectra (inferred) |
|---|---|---|
| 40650 | source near the end of its expected life | valid; more noise and drift as it weakens |
| 60153 | laser wavelength calibration required | all bands shifted by the same fraction; heights right |
| 60139 | performance test due (every 168 h) | no fault; nothing has checked the bench lately |

## Built-in polystyrene

The empty beam (`OPF=0`), then the film (`OPF=1`), with the defaults above; references and limits in `src/core/filmcheck.h`. The film's
thickness is unknown; "Poly50" may be a 50 µm one (inferred from the name). After the check the film stays in the beam until the next
measurement, whose request opens the wheel again (`OPF=0`).

## Unknown

- A measurement by time (`SOT=1`) and 32 cm-1. 2, 8 and 16 cm-1 were measured with an empty beam only (water lines and the 100 % line right).
- What it does with an unlisted parameter (LibreIR sends none).
- Whether registering as `LIBREIR` matters to it, or to its own PC afterwards.

## Measured with LibreIR

2026-12-23, on the real bench: connect, 19 runs of 16 scans (13 at 4 cm-1, two each at 2, 8 and 16), Stop, and the film check: all bands within 0.51 cm-1 (limit 1.0),
noise 0.068 %T RMS; the bench was idle afterwards, with no file left. No certified standard was measured. Next: Check signal, with the
operator beside the bench.

## Checklist: the first supervised try

Bring: a laptop with LibreIR and an Ethernet port, a camera. The instrument responsible agrees and is present. About 20 minutes.

1. **Before:** on the bench's own PC, close its program. Photograph the bench's lamps. Note where the network cable goes.
2. Move the cable from that PC to the laptop. Laptop: fixed address 10.10.0.100, mask 255.255.255.0, no gateway (*Help → Network set-up*).
   Wi-Fi off. `ping 10.10.0.1` answers.
3. LibreIR: *Instrument → Traffic log* on. Choose *Alfie*, **Connect** (this only reads). Expected: a yellow dot. *Diagnostics*:
   Source, Laser, Bench ready and Messages yellow, the rest green. Photograph it. **If it differs, stop here** and keep the pages.
4. In a browser, save `http://10.10.0.1/datafile.htm` and `http://10.10.0.1/report.htm` (never seen).
5. Sample compartment empty and closed. Resolution 4 cm⁻¹, 16 scans, **Measure background** once. Expected: about 20 s, then a single channel
   with its maximum between 1000 and 2500 cm⁻¹ and the CO₂ band at 2349 cm⁻¹. Meanwhile save
   `http://10.10.0.1/stat.htm` in the browser once while it scans and once at the end.
6. *Instrument → Check with the built-in polystyrene…*, **Start check** (about 40 s). Photograph the result.
7. **If something differs:** press Stop, not Abort. Do not repeat it more than once. LibreIR has put the bench's pages in
   the day's folder (`bench-pages-…`): keep that whole folder and photograph the message. With a file but a strange spectrum, keep its `.0` file.
8. **Back to the bench's own PC:** Disconnect in LibreIR, put the cable back where it was, start the PC's program and measure a
   background there. If it does not connect: switch the bench off, wait 10 s, switch it on, wait until its lamp is as in step 1, start the
   program again. The clock (set by LibreIR) and the owner's name are set again by that program when it connects (inferred).
9. The pages name the instrument, its owner and the PC: keep them private.
