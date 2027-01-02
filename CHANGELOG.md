# Versions

Newest first. "The simulator" means LibreIR's own simulator of the bench.

## 0.11.12 (2 January 2027)

- A CSV with several data columns opens every column as its own spectrum, named from its heading, all overlaid on
  Compare (before, only the first column was read). Deviation and error columns (SD, std, error, uncertainty, ±) are left
  out (never taken as the axis); %T beside absorbance is converted to one quantity, the chosen ordinate in the window and
  `--remote` (the reply says what is shown and saved), the first column's in `LibreIRCLI open` (A = 2 − log10 %T; points
  at %T ≤ 0 left out and counted; a column with no point left is listed). Each heading's unit decides ("Film (%T)" as
  "%T"); a column without a unit takes the first one's only when that was stated and the values fit; other quantities
  (temperature, a wavelength column) are listed, not shown. Quoted headings keep commas, quotes and line breaks. The window, `LibreIRCLI open` and `--remote open` give the same
  notes. Compare's "+ Open files…" and `compare add=FILE` take every column, too. LibreIR's comparison CSV opens again
  with each spectrum on its own axis and in the unit it was saved in; titles with commas are quoted. Only the unit
  after a spectrum's name is read there (a title may say "4 cm-1" or "std"), and processed spectra keep their label.
  An SD or label column first, with an empty or text cell on the first row, no longer hides the data; an inch mark
  (2") in a line above the table no longer stops the file from opening; "%T(sample)" reads as %T again.
- LibreIR's own CSV opens with its title, measurement time and every setting it wrote (resolution, scans, zero filling,
  apodization, the bench settings ...), so a reopened file looks like a fresh measurement; settings objects are now
  written as JSON. A spectrum is shown as "title (file name)", so repeats differ (Result title, Compare, saved comparison).
- JCAMP-DX: the measurement time (`##LONGDATE`) is read.
- Compare: the † on a spectrum whose %T scale was guessed now also covers CSV files; its hover note says the scale was guessed.

## 0.11.11 (2 January 2027)

- The usage log (logs/usage.csv) saved again by a spreadsheet is read: semicolons or tabs between the columns,
  Windows-1252 text, dates written back as "2027-01-02 09:00" (before, such a log was kept but not read).
- A usage log that can't be read for certain (a column the program does not write, a row of another width, a quote
  left open, a date that can't be read) is still never changed; the reason is now given at sign-in, without blocking
  remote control, and in the admin window. Export CSV says so, too.

## 0.11.10 (2 January 2027)

Reading files (checked with made-up files in every layout):

- Text files in any encoding: UTF-8 with or without a byte order mark, UTF-16 (little or big endian, with or without a mark), Latin-1; line ends `\n`, `\r\n` or `\r`. A JCAMP-DX file with a byte order mark or in UTF-16 was read as a table before (ordinate lost); titles in UTF-8 came back garbled.
- CSV and text tables: decimal commas with `;` or tabs between the columns ("3000,5;0,25" was read as 3000 and 5); an empty cell is a missing value (the next column was taken instead); a wavelength column in nm or µm is turned into wavenumbers (it was read as cm-1), a wavelength without a unit is refused; "Transmittance", "%T" and "Reflectance" headers are recognised (they were read as absorbance), a transmittance without % is read as a fraction when no value is above 2 and the note says so; only the line just above the numbers names the columns.
- JCAMP-DX: a file whose `##NPOINTS` disagrees with its data is refused with both counts (points were cut or put at the wrong wavenumbers); an abscissa other than wavenumbers or a wavelength is refused; reflectance and Kubelka-Munk are shown as they are, labelled (they were shown as a single channel); a file with several spectra opens the first and says how many there are.
- The usage log is never replaced when it can't be read in full (a spreadsheet saved it with semicolons, rewrote the dates, or the file can't be read): the new row is refused with the reason.
- The day's `log.csv` quotes names with a comma, so the columns stay.

## 0.11.9 (2 January 2027)

- Norton-Beer weak, medium and strong apodization (Norton & Beer 1976, with their 1977 errata; coefficients as tabulated by Naylor & Tahic 2007). The default stays Blackman-Harris 3-term.
- Phase correction of double-sided sweeps: Mertz's method can be chosen (Advanced settings, Calculation; `set phase=mertz`). The default stays the magnitude. The magnitude never goes below zero, so bands near 0 %T sit on a small positive floor; a measurement with such a band says so under the spectrum and suggests Mertz. The phase correction used is saved in the CSV and JCAMP-DX files.
- Film check: the noise is turned into absorbance at the measured transmittance, not at 100 %. This only changes which weak bands are placed, and only on dark films.
- Compare: a spectrum whose transmittance scale was guessed from its values (a JCAMP-DX file from another program) is marked with a † on its chip; the tooltip says what was assumed.

## 0.11.8 (2 January 2027)

- JCAMP-DX export writes transmittance as a fraction (1 = 100 %), as the standard means; the window still shows %T. Files LibreIR wrote before (0.11.7 and earlier, in percent) open as before, also when every value is below 2 %T: their `##ORIGIN` line says which version wrote them. Files from other programs are read as before (a largest value up to 2 is taken as a fraction), and the spectrum's note says which was assumed.

## 0.11.7 (1 January 2027)

- Single-sided sweeps (the zero path difference near one end of the sweep) are now phase-corrected by Mertz's method: the phase comes from the short part measured on both sides of the zero path difference, at the phase resolution. Before, the magnitude of the transform was used, which made bands 1.5 to 1.7 times too wide and narrow bands too shallow. Double-sided sweeps are calculated as before. Spectra saved earlier are not changed: open the file with the interferogram again, or transform it again, to get the corrected spectrum. The single channel's `phase_correction` says `Mertz`.

## 0.11.6 (31 December 2026)

- At the start LibreIR asks which spectrometer is at the network address (it reads the bench's first page, nothing else) and selects Harry or Alfie in the instrument menu if one answers; it does not connect. Nothing answers: the spectrometer chosen last, as before. Selene chosen last stays selected when Harry's pages answer (they are the same). A bench another LibreIR on this computer is connected to is not asked; the simulator and Sally are not asked. The answer must come within 1.5 s. `state` says what was found (`startup_probe`).

## 0.11.5 (31 December 2026)

- The instrument menu has **Simulator** again, as its last entry; Help > Practice run is gone. The panel at the left chooses the spectrometer it simulates. Every start is on the spectrometer chosen last, also when the simulator was used last. Files open always.
- Command line: `simulator on` and `simulator off` replace `practice`; `window` says `simulator`. Refused while a job runs: stop it first.
- Quit asks while a job runs. A simulated spectrum keeps "(simulated)" in its title after the simulator is left.

## 0.11.4 (29 December 2026)

- `LibreIRCLI ... --host 10.10.0.1` finds out by itself whether Harry or Alfie is at the address, as the window does; it assumed Harry. To tell them apart it reads the bench's first page only.
- Only one LibreIR on a computer can be connected to a bench at a time. A second one (another window, or the command line beside the window) is refused before it sends anything, with what to do: disconnect the first, or drive it with `--remote`. Two programs could both send commands before, and a run could be disturbed. The lock ends with the program, also after a crash.

## 0.11.3 (26 December 2026)

- From the command line, the Selene test (Help) reached a spectrometer although nobody had signed in at the window. Now it is refused there, as everything else; in the practice run (selene-sim) it works.
- *Stay signed in* cannot be pressed from the command line for somebody who signed in at the window, also not in a practice run.
- A command that needs somebody signed in says so.

## 0.11.2 (in preparation)

Everything in the window can be done from the command line: `LibreIRCLI --remote commands` lists every control and menu entry with its value and choices; `--remote panel.scans 32` sets one; `window`, `page`, `answer`, `picture`, `practice` and `quit` come on top. Questions are answered with a second call. The commands there were stay as they are. Who was signed in from outside gets the practice run only, no real spectrometer. The first administrator password is set at the window. The instrument menu lists spectrometers only: files open always, and the simulator is Help > Practice run, with the same steps as a spectrometer. Exit code 2: wrong call, or no program answers.

Clearer texts: "Measuring time", "Background", "repeat 2 of 5"; long times in h and min, also in the usage log. A spectrometer that reports a fault shows "fault", not "idle". Advanced settings: "Measure the sample 5 ×". Administrator: "Export usage log…", and long lines of a session's log wrap.

## 0.11.1 (25 December 2026)

Check signal shows the interferogram around its centre burst (or the single channel), the peak height against full scale and its course over the last minute; Disconnect stops it first; every axis has its label and unit; a saturated detector is reported.

## 0.11.0 (23 December 2026)

Alfie measures: backgrounds, samples and the check with its built-in polystyrene run on the bench itself (every scan read as the bench gives it, the wavenumber scale from the laser as measured with the scans); Check signal for Alfie (simulator only so far); its usual transmission method is the default there. After a broken connection the bench is brought to rest and emptied before the next measurement; results say when a measurement ended early, scans were lost or the laser was not measured. Windows: LibreIR has an installer id of its own (it shared LibreSorb's; on a PC with both, install LibreSorb again first, then this version).

## 0.10.0 (22 December 2026)

Alfie, the teaching lab's small bench (tested on the simulator only), with a check against its built-in polystyrene and its warnings in plain words. A background belongs to the bench it was measured on: after a change of bench, or after the simulator, LibreIR asks for a new one.

## 0.9.10 (22 December 2026)

One instrument menu at the top left, the same in every program: Files only, the instrument, or the Simulator; choosing never connects (press Connect), and the last choice is selected again next time.

## 0.9.9 (21 December 2026)

Sally: the pause after each of the bench's replies is never shorter than 12 ms (LIBREIR_SALLY_GAP_MS can only lengthen it).

## 0.9.8 (21 December 2026)

Sally: a pause of 12 ms after each of the bench's replies before the next command, as the bench's own software keeps.

## 0.9.7 (21 December 2026)

Compare: an offset step and an angle typed in (a waterfall, peak marks shifted with their spectrum); the demo measures a protein (BSA) film live.

## 0.9.6 (20 December 2026)

Start on the sign-in page takes the highlighted name however it was chosen (mouse, keyboard or assistive tools) and asks for one if none is chosen. LibreIR --demo signs in as Guest with settings and data of its own.

## 0.9.5 (20 December 2026)

The simulators measure in seconds and show real spectra (a polystyrene test film that goes in for the sample and out for the background, on Harry and Sally); the instrument traffic shows in a bar at the bottom of the window.

## 0.9.4 (15 December 2026)

Sally's commands as recorded on its cable (high limits up to a third of the laser, automatic gain order, changer moves only when needed); the link adapter's start-up tested on Sally, measurements not yet. Installers for Windows, macOS and Linux.

## 0.9.0 to 0.9.3 (14 December 2026)

**Sally through the link adapter**

Sally's PC interface card is replaced by a small USB link adapter (a Raspberry Pi Pico 2 and two logic chips; parts,
wiring and firmware in `firmware/link-adapter/`, printable guide `BUILD.pdf`). Plug the adapter into the laptop and
Sally's cable into the adapter, choose *Sally* and *Connect*: LibreIR finds the adapter on any USB port.

- LibreIR sends the bench the same settings, in the same order, as the original software did (taken from recordings
  of it measuring on Sally), reads the raw interferograms, co-adds the forward and backward scans and computes the
  spectrum on the PC, as for Harry.
- Background, sample, Check Signal, Stop (keeps the scans so far) and Abort work as on Harry, with every acquisition
  mode, both laser ranges, the gain switch and automatic or fixed gain (background and sample may differ).
- The signal gain list is built in (Sally's set-up file has none): automatic and ×1 to ×128. LibreIR reproduces the
  original software's whole recorded session command for command (`tests/test_sallywire.cpp`).
- Venting and evacuating stay on the bench's own controls.
- When something goes wrong, the message says in plain words what happened and what to do; the bench's own codes go to
  the traffic log (Diagnostics). The bench's own self-test answer is shown in the status dot.
- No interface card, its board files or the old PC are needed any more; Sally's set-up file is still read for the
  lists and the laser.
- Untested on Sally itself: the adapter has passed its own loopback tests; the first contact with the bench is next.

## 0.8.2 (11 December 2026)

**The calculation in methods**

Zero filling and apodization are saved in user and lab methods and set again when a method is loaded (older methods
keep the current choice). An experiment file's zero filling is taken over, and its apodization when it is
Blackman-Harris 3-term; other apodizations are listed as left out. The derivative axis reads dA/d(cm⁻¹) and
d²A/d(cm⁻¹)². Checked against spectrometer files recorded on Harry: zero filling 2, 4 and 8 with Blackman-Harris
3-term match the instrument's own single channels to 6e-5 of full scale (RMS).

Also fixed after two code reviews: a measured result keeps its own background when the calculation or A/%T changes
(a newer background no longer replaces it); the live view uses the chosen calculation; single-sided interferograms are
apodized around their zero path difference; a flat zero spectrum no longer stops the plot; missing values stay missing
in JCAMP-DX files; smoothing is skipped on unevenly spaced wavenumbers; the Compare peak list is one table. The scan range
must now be at least four times the resolution.

## 0.8.1 (10 December 2026)

**Zero filling and apodization**

LibreIR computes the spectrum from the interferogram itself, so *Advanced settings → Calculation* now offers the zero
filling factor (1, 2, 4, 8; default 2) and the apodization (Blackman-Harris 3-term, the default, Blackman-Harris
4-term, Happ-Genzel, triangular, boxcar). Nothing is sent to the bench: when they change, the last background and
sample and an opened spectrometer file are computed again from their interferograms, without measuring again. The
defaults give exactly the same numbers as before. Saved files record both. Harry and Selene (Sally's spectra come
from its own calculation). Tested on the simulator and synthetic interferograms only.

Also fixes to the processing from two code reviews: derivatives only on evenly spaced wavenumbers; missing values
no longer make bands; the noise for peak picking is carried through the smoothing (smoothing no longer turns noise
into peaks); orders 2 and 4 for smoothing (2 and 3 give the same smoothing); processed files open again as processed
data; Compare shows when the spectra's scales differ and copies or saves their peaks.

## 0.8.0 (10 December 2026)

**Processing**

The *Processing* chip above the plot holds four steps, applied after the baseline in this order to what is shown,
to the Result and to every spectrum in Compare, so spectra can be compared right after measuring. The raw data are
never changed.

- **Smooth:** Savitzky-Golay over 5, 9, 15 or 25 points, polynomial order 2 or 4.
- **Normalise** (absorbance): total area = 1; maximum = 1; minimum 0, maximum 1; area between two wavenumbers = 1
  (e.g. a reference band); or an offset that sets the mean between two wavenumbers (a region without bands) to 0.
- **Derivative** (absorbance): 1st or 2nd, as a Savitzky-Golay derivative over the smoothing window (9 points when
  smoothing is off), so it is smoothed in the same step; per cm⁻¹.
- **Peaks:** noise-based: bands that stand out by more than a signal-to-noise threshold (default 10) are marked
  and labelled on the plot (maxima in absorbance, minima in %T and in a 2nd derivative). The list can be copied or
  saved as CSV.

Files saved from the window record the steps (`# processing:` in CSV, `##$PROCESSING=` in JCAMP-DX) and the
peaks; while processing is on, each measurement also saves `<name>_processed.csv` next to the raw files. For
agents and scripts: the `process` command (see AGENTS.md). The calculations follow LibreRaman's and are tested
against known values; tried on the simulator only.

## 0.7.2 and 0.7.3 (10 December 2026)

**Command line for the administrator**

In administrator mode, Diagnostics has a *Command* box: type one bench command (a name with an optional value, e.g.
`MSR56=4`), press Enter, and the bench's answer appears below with this connection's earlier commands. The command is
sent as typed and not checked, so it is for administrators only: users do not see the box, and Session refuses it for
them (also from the CLI and API). Every command and its answer is written to the session log. Harry and Selene;
Sally's bench takes no text commands. Untested on the real bench (simulator only).

## 0.7.0 (10 December 2026)

**Status dot and Diagnostics**

The dot in the top bar shows the bench's health: grey not connected, green OK, yellow warning, red fault (the bench
reports it cannot measure). Click it (or *Instrument → Diagnostics…*) for one tab per part with its state, what the bench reports and
what to do; *Check again* reads the bench's report again. What each bench reports:

- **Harry, Selene:** the bench's diagnostics page (source, laser, interferometer, detectors, motorised parts, bench
  ready: each "OK" or not) and its message page, read on connect and on *Check again* (the same pages as before; no
  new requests); Harry also its vacuum states. "OK" is green; "bench ready" not OK is red; any other result is shown
  as the bench gives it and marked *unknown* (yellow): only "OK" has been seen so far, so the bench's words for a
  source or laser near the end of its life are not known yet.
- **Sally:** through the link adapter (0.9.0), the bench's self-test answer and any setting it refuses, shown as read
  (yellow). (Through the old interface card: the fault texts the board passed on, each mapped to its part.)
- The simulators report a warning or a fault on request (left panel, *Simulator → Bench reports*).

Also new: blue is LibreIR's colour (buttons, selection, the spectrum) in the dark and light themes; administrator
controls are marked violet, and the second spectrum in comparisons is amber.

**Untested on real hardware:** the warning and fault states of all three benches (Harry has only been seen
reporting "OK"; Selene and Sally have not been connected to LibreIR).

## 0.6.2 (10 December 2026)

**Selene test**

*Help → Selene test…* runs once, unattended (about 5 minutes), on Selene's computer: the network, the bench
(connect, status, a short background in the sample compartment and, if the detector is cooled, through the
microscope), the microscope's switches and panel, each serial port (to find the stage), the stage (position; if
allowed, a step in X and Y and back, then the joystick), and each camera (its formats and one picture). It saves
one report file (`LibreIR-Selene-test-<date>.json`, with a short `.txt` summary) on the Desktop: e-mail it back.
Only requests LibreIR already sends are used; the stage moves only when allowed. Without the window:
`LibreIRCLI selene-test --moves --out DIR` (no camera).

## 0.6.1 (10 December 2026)

**Eos's stage and camera (simulator)**

Untested on the real stage and camera; *Selene (simulator)* simulates both (a made-up sample that moves with the stage).

- Left panel, *Microscope*: the stage's position, arrows that move it by a chosen step (1 µm to 1 mm), *Go to* X/Y
  and *Joystick* (off: the stage stays where the joystick left it). Moves stay within the stage's travel.
- A *Camera* tab next to *Compare*: the microscope's camera live, a cross in the middle of the view, *Save picture*
  (PNG named after the sample and the stage position).
- The stage's serial port and the camera (any USB video camera or grabber) are chosen in *Connect* (administrator).
- Agents and the command line: `stage` (connect, move, joystick, position); see AGENTS.md.

## 0.6.0 (10 December 2026)

**Selene and its microscope (simulator)**

Selene (a small purged bench with an IR microscope, Eos) joins Harry and Sally. Untested on Selene itself: built from
the bench's instrument files and the original software's requests; *Selene (simulator)* runs without it.

- Pick *Selene* at the top left; the address is asked on Connect (10.10.0.1; *Help → Network set-up*).
- No vacuum controls: Selene is purged with dry air or nitrogen.
- Left panel, *Microscope*: where the beam goes (*Sample compartment* or *Microscope*: the microscope's detector,
  cooled with liquid nitrogen; each needs its own background), *IR* / *Visible* and *Reflection* / *Transmission*
  (the same as the buttons on the microscope's base).
- Not yet: maps.

## 0.5.6 (10 December 2026)

- *Help → Harry network set-up*: how to give the computer its fixed address (10.10.0.100) on Windows, macOS and
  Linux. A failed connection to Harry points there.

## 0.5.5 (9 December 2026)

**Sally's own experiment settings**

The original software's blocks were reproduced byte for byte in a virtual machine from Sally's own set-up and
experiment files, then each setting was changed on its own. LibreIR now sends the same:

- A high limit above half the laser wavenumber measures up to the full laser range (twice the points, as Sally's own
  experiments do); below it, the range stops at half the laser as before.
- The gain switch (a higher gain away from the centre burst, over a window of points) and its window, the phase
  correction's direction (as Sally's experiments use) and the delay between repeats are settings, and are read from
  experiment files.
- The gain actually used is sent with the run; the automatic gain's search runs with the low-pass filter open; a
  background with a fixed gain starts as the original software does.
- Untested on Sally itself.

## 0.5.4 (9 December 2026)

**Sally as it really answers**

Corrected from a recording of the original software measuring on Sally:

- Sally's board reports each finished result separately (interferogram, phase, single channel, ratio). LibreIR
  0.5.3 waited for the wrong one and would not have finished a measurement on Sally; it now reads them as they come and
  asks for the background's single channel as the original software does.
- Progress shows the scans actually done.
- The bench's routine replies no longer appear as messages; only faults do.
- Scan start rounded as on Sally (one point off before).
- LibreIR itself is still untested on Sally.

## 0.5.3 (9 December 2026)

**Sally's set-up file**

- Sally's scan start now follows the interferogram peak position in Sally's own set-up file (it had been fixed to an
  older copy's value, 143 points off on Sally).
- Stop before the first scan has finished ends at once with a clear message instead of waiting.
- Untested on Sally itself.

## 0.5.2 (9 December 2026)

**Sally's sample changer**

- **Sample changer** on Sally: when the bench's set-up file has the changer, the right panel shows the sample and
  background positions (background position, 1 to 15). Experiment files bring their positions along. A background
  stays valid when only the sample's position changes.
- Sally's board answers follow the board's own program more closely: LibreIR checks that the board program started,
  waits for an actual result rather than a status flag, and logs the bench's and board's faults (no pressure,
  laser missing, data overrun, resolution too high ...) with plain advice.
- Untested on Sally itself (the link adapter is not built yet).

## 0.5.1 (9 December 2026)

**More of Sally (simulator)**

- Sally's settings as on the original software: all six acquisition modes (single/double sided, normal, fast return,
  forward-backward), the four correlation modes and the phase resolution (16 to 256 cm⁻¹, default 128), with the
  interferogram sizes worked out the same way (checked against 13 recorded runs from 0.25 to 32 cm⁻¹).
- **Check signal** on Sally, as the original software does it (a fast single-scan preview, repeated).
- **Stop** on Sally ends the run after the current scan and keeps the result; **Abort** abandons it.
- Untested on Sally itself (the link adapter is not built yet).

## 0.5.0 (8 December 2026)

**Sally (simulator)**

- **Sally** (the older vacuum bench run through an interface card) can be picked at the top left. LibreIR needs three
  files from the instrument's original software on Sally's PC: the interface board's program, the bench firmware and
  the bench set-up. The administrator chooses that folder once (*Instrument → Sally's instrument files…*); the files
  are read from there at each connect and are never copied into LibreIR or shipped with it.
- LibreIR will reach Sally through a small USB link adapter in place of the PC's old interface card: a Raspberry
  Pi Pico 2 with three buffer chips. The firmware (`firmware/link-adapter`; the `.uf2` files are with each release)
  finds the link speed and which cable pin does what by itself at each connect, and has a loopback self-test; the
  adapter itself is not built or tried on Sally yet. Until then, **Sally (simulator)** runs every measurement the way LibreIR will run it on Sally: the same commands in
  the same order as the original software (worked out from it; see `protocols/sally.md`), with a simulated board and
  a polystyrene test film. Settings Sally does not have are not shown; vacuum is not offered for Sally (the original
  software has no vacuum control for it either).
- **Untested on Sally.** Harry is unchanged (the program now drives either bench through one interface).

## 0.4.8 (8 December 2026)

- Measuring with the sample compartment vented is allowed: it is a choice, not an error. Each
  spectrum keeps the compartment state; when the background was measured at another state than the sample, the
  program says so (water and CO2 bands will not cancel) and suggests a new background.
- **Live view** is a tick box in the right-hand panel (under the scan settings), always at hand.
- Stop and Abort, as before: **Stop** ends the run and keeps the scans so far; **Abort…** (next to Stop while measuring,
  and Measure → Abort) discards the run, so nothing is saved.

## 0.4.7 (8 December 2026)

- Experiment files from the vendor software (`.xpm`) open as methods: **Load…** under Method takes them, and the
  administrator imports many at once as lab methods (Admin ▸ Lab methods ▸ **Import experiment files…**).
  Resolution, scans or minutes, range, aperture, source, detector, filters, gains, preamp, velocity, acquisition
  mode, phase resolution and delays are read; values this spectrometer does not offer are left as they were and
  listed. All 20 of Harry's experiment files load completely (Sally's load too, without Sally's own detector,
  aperture and source, until LibreIR drives Sally).

## 0.4.6 (8 December 2026)

From the 2026-12-08 run on Harry:
- Gain defaults to automatic and the live view is on by default, as in the vendor software.
- The delay after a device change is the bench's own wait before scanning; repeats keep their interval start to
  start (the bench waits out the rest), as the vendor software does. The delay before measuring is stored in the file.
- After a lost link LibreIR polls less often (5 s up to 40 s) and registers with the bench again before going on;
  status requests never queue up. Check Signal asks for the status once a second instead of four times.
- The bench's message log is shortened in the saved settings.

## 0.4.5 (4 December 2026)

- Every sign-in and sign-out starts from the default settings (Current settings back to the defaults, the
  administrator's settings included); they go to the bench with the next measurement, as before.

## 0.4.4 (3 December 2026)

- Neutral names throughout: the instrument is listed as Harry (and Harry (simulator)); the bench's own files are
  called spectrometer files and are saved as `.0`. Raw files saved by earlier versions still open (read by content).

## 0.4.3 (3 December 2026)

- Settings are split between users and the administrator. Users set resolution, scans, range, aperture, the sample
  compartment's vacuum, the detector, the delay before measuring and repeats; source, beamsplitter, optical filter,
  scanner velocity, data limits, gains, preamps, signal filters, wait for, external trigger, acquisition mode,
  correlation, phase resolution, the delay after a device change, the bench vacuum and lab methods are the
  administrator's. Users don't see them; the program (and the API) refuses them unless in admin mode. A lab method
  applies its administrator settings for a user; users' own methods keep only the user settings.
- In admin mode, admin-only controls have a violet left border (blue until 0.7.0) and an "Admin" tag; an Admin section in the side panel
  (bench vacuum, Usage log…, Admin settings…) and an Admin menu open the admin window's tabs.
- Usage log: a green/orange/red marker per session (normal, warnings, errors), a Duration column, sorting, a filter by
  user or group with the total time under the table, and the duration (minutes) in the CSV export. The session log
  marks every entry the same way, shows errors in red, filters to warnings or errors, and opens at the first error.

## 0.4.1

- **Nothing scrolls** at 1536×864 (125 %): the measurement buttons, the background, the scan settings and the sample
  compartment are on the right; method, advanced settings, the bench (administrator) and the simulator's test film
  on a panel on the left that folds away to a thin strip (« / », *View → Hide side panel*, F9).
- **Instrument menu** at the top left: *Files only* at the start, a spectrometer (then press *Connect*), or the *Simulator*, ready at once (which spectrometer it plays: left panel, *Simulator*). The last choice is selected again at the next start, not connected. A red **SIMULATOR** banner shows while the simulator is in use.
- **Scans or time** can change without a new background; resolution, range, aperture and the other settings of the
  spectral axis still need one.
- **Vented sample compartment:** see 0.4.8 (measuring vented is allowed).

## 0.4.0

**Several users on one instrument**

For a shared instrument with many users (untested on Harry; tested with the simulator):

- **Sign in.** The program starts with *Who is measuring?*: the last user, when, and their notes; one search box
  over the user list (type part of a name), then **Start**. No password for users. **New user…** asks for a name and
  a group; names that look like one already in the list (any case or accents, a shared word or start, initials,
  a typo) are offered first (*Is this you?*), so one person keeps one folder. The same
  name twice is refused. The list is `users.json` in the data folder.
- **Folders.** Spectra go to `<data>/<user>/<date>/` (files from before 0.4.0 stay in `<data>/<date>/<operator>/`
  and open as before). **Method** in the side panel: all measurement settings (resolution, scans, aperture, range
  and every advanced setting) with a name and a note, saved in `<data>/<user>/methods/`; the lab's methods in
  `<data>/methods/` are listed for everyone and saved by the administrator.
- **User menu** (top right): My folder, Report a problem (a short note, shown to the next user and in the admin
  window), Sign out. **Auto sign-out** after an idle time the administrator sets (15 min by default, or off),
  never during a measurement, background or Check signal, with a 60 s warning.
- **Administrator** (*Admin…* on the sign-in page; the password is set the first time and kept salted and hashed
  in `admin.json`): venting and evacuating the bench (hidden for users, who can vent and evacuate the sample
  compartment), and the **admin window**: the usage log (start, end, user, group, spectra, vacuum at sign-out,
  signal level, notes and errors, how the session ended; problems and a vented instrument highlighted; a row
  opens that session's whole log with every measurement, its settings and file, vacuum changes, Check signal
  levels, errors and the instrument traffic), users (add, rename, group, merge, retire), problems, the Check
  signal trend, lab methods, and settings (data folder, instrument address, auto sign-out, password); Export CSV.
- The usage log is `<data>/logs/usage.csv`, with one log per session in `<data>/logs/sessions/`.
- Agents and scripts follow the same rule: `vacuum part=bench` is refused unless the session is the
  administrator's (`admin password=...`, or `--admin-password` for the command line); nothing is measured from
  outside while nobody is signed in.

## 0.3.3

- Fixes from a review on the simulator: Enter in the Abort question keeps measuring; the Operator box no longer saves
  every keystroke as a new operator; Compare wraps its list instead of widening the window past the screen;
  Settings ▸ Data folder takes effect; the sample name follows changes made by agents; clearer messages.

## 0.3.1 (2 December 2026)

- Plainer wording throughout the window (no development notes in the interface; test status is here and in
  Help ▸ About). The Vacuum controls sit right below Measure, and the Advanced settings show long names in full.

## 0.3.0 (2 December 2026)

- **Every measurement setting the vendor software sends**, sent the same way and in the same order (checked against the vendor software's own
  requests): resolution, scans or a time in minutes, aperture, the range shown and *Live view during the sample* in
  the panel; under **Advanced settings…**: source, beamsplitter, optical filter, detector, scanner velocity, gain and
  preamp (sample and background apart), high- and low-pass filters, the wanted range sent to the bench, acquisition
  mode (DD, SD, DN), correlation mode, phase resolution, delays, wait-for-ready, external trigger, repeated
  measurements. The choices come from the bench's own lists, read on connect. Defaults are what the vendor software sent on Harry.
- **Stop** keeps the scans measured so far (as the vendor software's Stop); **Measure → Abort** discards the run, after a
  warning (the bench's answer to the vendor software's Abort crashed the vendor software on Harry; LibreIR sends it once and never retries).
- A measurement that ends early says so ("Stopped after 5 of 64 scans."), on the screen, in the list of spectra and in the
  files. A stopped background is used only when the operator chooses **Use**; on the command line only with
  `background --use-stopped`, or afterwards with `stopped-background --use`; the answer has `stopped` and `in_use`.
- Bands of a too thick sample are marked "cut" (above A 2.5, or lower for a noisy measurement; see the Help).
- **Check signal**: one-scan previews over and over (as the vendor software 6.5's Check Signal), with the interferogram's peak
  amplitude; nothing is saved.
- **Live view**: the sample's spectrum as the scans come in. **Repeat the sample**: n files against one background.
- Only the defaults, 4 and 2 cm⁻¹, 8 and 4 mm, and 10 and 20 scans have been used on Harry. LibreIR's spectrum
  calculation is checked for the double-sided forward-backward mode (DD) only.
