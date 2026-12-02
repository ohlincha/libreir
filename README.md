# LibreIR

Open software for Bruker FTIR spectrometers. It drives a **VERTEX 80v** over its Ethernet link, measures a
background and samples, computes the spectrum from the interferograms on the PC (the same way OPUS does), shows
absorbance or %T, controls the vacuum, and saves every measurement. It also opens OPUS, JCAMP-DX and CSV files.

**First run on Harry 2026-12-02 (0.2.0): connect, background, two samples, vent/evacuate; no errors.** Everything else is untested on real hardware. The driver follows a recording of OPUS talking to the bench and was tested against a
built-in simulator. The spectrum calculation matches OPUS's own on 7 recorded files (5.6e-5 RMS of the maximum).

## Using it

1. Connect this computer to the bench's network (OPUS used 10.10.0.1 for the bench). Close OPUS.
2. Click the bench at the top left and connect.

**Without an instrument:** *Instrument → Use the simulator*, or start *LibreIR (simulator, no instrument)*
(`LibreIR --demo`). The simulator behaves like the bench (vacuum, scans, timings) and has a polystyrene test film:
take it out for the background, put it in for the sample (*Simulator: test film in the beam*).
3. Measure a background with the empty beam, then put the sample in and press **Measure**.
4. Everything is saved in `~/LibreIR/<date>/<operator>/`: the bench's own file (`.opus`, opens in OPUS), the spectrum
   as CSV and JCAMP-DX, the single channel, and a sidecar with all settings; a `log.csv` lists the day.

**Baseline** (next to A / %T): *Rubberband* (automatic, stretched under the spectrum) or *Your own points* (click
where the spectrum should be zero; Done shows the result). The raw data are always kept; with a baseline chosen, each
measurement is also saved corrected (`_baseline_corrected.csv`).

**Compare** (third tab): add the result or open files (OPUS, JCAMP-DX, CSV; several at once); one chip per spectrum
(✕ removes it); *Offset* stacks them apart; *Save all as CSV*. A / %T and the baseline apply to all.

**Zoom:** drag a box; Ctrl+wheel or + / − for the cm⁻¹ axis; the wheel stretches the y axis (0 stays put); a touchpad
pinch; double-click or 0 shows everything.

Settings: resolution 4 or 2 cm⁻¹, scans 1–1000, aperture 8 or 4 mm (the values OPUS was seen to use), and the range
shown. Vacuum: vent or evacuate the sample room or the bench (click the vacuum status in the top bar).

## For agents and scripts

`LibreIRCLI` prints JSON. `LibreIRCLI measure --host sim --name film --out film.csv` runs a whole measurement on the
simulator; `LibreIRCLI --remote state` reads the running program's session. See [AGENTS.md](AGENTS.md).

## Safety

- LibreIR sends only requests OPUS was seen to send (checked right before each one), with parameters inside the
  values seen. It never sends OPUS's *Abort* (`BRK=1`): the bench's answer to it crashed OPUS. *Stop* is supported.
- Nothing is sent without an action by the operator (or an agent acting for them).

Author: C. André Ohlin, Umeå University.

License: MIT. The bundled fonts (Inter, JetBrains Mono) are under the SIL Open Font License 1.1. Not affiliated with
Bruker; OPUS is a trademark of Bruker.
