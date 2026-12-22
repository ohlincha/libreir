# The teaching bench: the protocol

A small transmission bench in the teaching lab (the name *Teaching* is a placeholder). No command has been sent to it by
LibreIR, and no traffic between it and its original software has been recorded. What is known comes from:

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
- **LibreIR's connect reads only:** `opuslinks.htm`, `cfg.htm`, `msg.htm`, `opt_comp.htm`, `diag.htm`, then `stat.htm` for the status.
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
| RDX | 2 detector, 8 sample temperature, 32 source, 34 "Ovp" | those, and 0 |
| SON | 0 to 3 | all |
| LWN | 10000 to 15000 | never sent |
| ITC | two stored laser calibrations, 1 and 2 (about 11614 and 11615 cm-1) | 2 |

No aperture (APT), low-pass (LPF), gain (GNS) or vacuum (VAC). The high-pass filter **is** listed.

## Measure

`/cmd.htm?WRK=1&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=101&HPF=1&BMS=1&DTC=0xFE60&VEL=7.5&AQM=DD`
`&HFW=8000.000000&LFW=0.000000&SON=0&PGN=1&OPF=0&CMA=44&COR=1&CHN=1&SOT=0&NSS=16&RDX=0&FSS=0&TSR=256&REP=1`

**Never sent to the bench. The whole form is inferred:** Harry's request in Harry's order, field by field against this bench's list:

- Every name in Harry's request (all but WRK itself) stands in Harry's own list. Seen. This bench's list lacks nine of them: **AMD, LPF, APT, PHR,
  LCL, LCH, GNS, DDM, DLR**. They are left out. That the original software leaves them out too is inferred.
- `ITC=2`: the message "Performance qualification is required" names `ITC=2`, and the saved spectra carry "IT Test 2". On Harry the
  value in `cfg.htm` for its ITC is the laser wavenumber in its files. So ITC picks the calibrated laser wavenumber. Inferred.
- `CMA=44`: the saved spectra have 44 as their correlation mode (as `COR`; here COR itself can only be 0 or 1). Inferred.
- HFW 8000, LFW 0, HPF 1, PGN 1, SON off, DD, 7.5 kHz, 4 cm-1, 16 scans: in the saved spectra. Seen.
- DLY was 5 s in the saved spectra; LibreIR's default is 0, as on Harry.
- `UWN=1`, `COR=1`, `FSS=0`, `TSR=256`, `RDX=0`, `CNM=Administrator`, the hexadecimal `DTC`: as Harry. Inferred.
- No DDM, so no progress files: no live view. A background and a sample are the same request.
- Check signal (WRK=3) and ABP: not offered. Stop `BRK=2` and Abort `BRK=1` are listed; Abort only on the operator's explicit Abort.

## Status and result

- `stat.htm`: `MSTCO` state (IDL seen), `SCAN`, `SRSC`, `SRTI`, `NERR` (18, seen while three messages stood in `msg.htm`), `STSO*` probe inputs. Seen.
- **The result file's name is not certain.** The page was idle and had neither `DAFI` nor `IMDAFI`. On Harry `DAFI` stands there only
  between the end of a measurement and the fetching of the file, so its absence fits, but it has not been seen here. LibreIR
  expects `DAFI`, with any plain file name. If the bench goes idle without it, LibreIR waits 6 s, reads `stat.htm`,
  `msg.htm` and `datafile.htm` ("Result Files" in the bench's own links; content unknown), saves them, and says so. It does not guess
  a file name.
- The words of the bench's answer to a measure request are unknown: whether it starts decides, not the text.

## Result files

From the saved spectra (seen): LWN = HFL (about 11615 cm-1), so the point spacing follows the laser as on Harry; 16384 transform points
at 4 cm-1 (LibreIR's own grid gives the same wavenumbers); zero path difference at point 5226; 15.9 s for 16 scans.
Inferred: the bench's file has the interferogram in the same block as Harry's, two sweeps of about 10450 points.
If the two directions are already averaged, LibreIR sees it from the number of points.
**The laser wavenumber always comes from the result file** (10000 to 15000 cm-1, else the file is refused); never Harry's.

## Diagnostics

`diag.htm` (seen): Scanner, Detectors, Diode Laser, IR Source, Automation Units, Instrument Ready; OK, or WARNING on yellow (#FFFF60). The saved
spectra carry the same kind of warnings, so the bench measures with them. Its word for a fault is unknown.
`msg.htm` (seen): a table with `ERTI` time, `ECOD` code, `ELVL` level, `ESEN` sender, `ECMD` command, `EMSG` text. Codes seen, with LibreIR's
plain words in `src/core/teaching.cpp` (`message`):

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

- Whether the bench accepts the request above, and what it answers.
- Where it names the result file, and the file's form.
- What it does with an unlisted parameter (LibreIR sends none), and what a Stop returns.
- Whether registering as `LIBREIR` matters to it, or to its own PC afterwards.

## Checklist: the first supervised try

Bring: a laptop with LibreIR and an Ethernet port, a camera. The instrument responsible agrees and is present. About 20 minutes.

1. **Before:** on the bench's own PC, close its program. Photograph the bench's lamps. Note where the network cable goes.
2. Move the cable from that PC to the laptop. Laptop: fixed address 10.10.0.100, mask 255.255.255.0, no gateway (*Help → Network set-up*).
   Wi-Fi off. `ping 10.10.0.1` answers.
3. LibreIR: *Instrument → Traffic log* on. Choose *Teaching*, **Connect** (this only reads). Expected: a yellow dot. *Diagnostics*:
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
