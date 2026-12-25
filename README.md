# LibreIR

Open software for FTIR spectrometers. It drives **Harry** over its Ethernet link and **Sally** through a small USB
link adapter (see *New in 0.9.0*), measures a
background and samples, computes the spectrum from the interferograms on the PC (the same way the vendor software does), shows
absorbance or %T, controls the vacuum, and saves every measurement. It also opens spectrometer, JCAMP-DX and CSV files.

**Latest release: [0.11.1](https://github.com/ohlincha/libreir/releases/latest)**: Check signal shows the interferogram around its centre burst (or the single channel), the peak height against full scale and its course over the last minute; Disconnect stops it first; every axis has its label and unit; a saturated detector is reported. 0.11.0: Alfie measures: backgrounds, samples and the check with its built-in polystyrene run on the bench itself (every scan read as the bench gives it, the wavenumber scale from the laser as measured with the scans); Check signal for Alfie (simulator only so far); its usual transmission method is the default there. After a broken connection the bench is brought to rest and emptied before the next measurement; results say when a measurement ended early, scans were lost or the laser was not measured. Windows: LibreIR has an installer id of its own (it shared LibreSorb's; on a PC with both, install LibreSorb again first, then this version). 0.10.0: Alfie, the teaching lab's small bench (tested on the simulator only), with a check against its built-in polystyrene and its warnings in plain words. A background belongs to the bench it was measured on: after a change of bench, or after the simulator, LibreIR asks for a new one. 0.9.10: One instrument menu at the top left, the same in every program: Files only, the instrument, or the Simulator; choosing never connects (press Connect), and the last choice is selected again next time. 0.9.9: Sally: the pause after each of the bench's replies is never shorter than 12 ms (LIBREIR_SALLY_GAP_MS can only lengthen it). 0.9.8: Sally: a pause of 12 ms after each of the bench's replies before the next command, as the bench's own software keeps. 0.9.7: Compare: an offset step and an angle typed in (a waterfall, peak marks shifted with their spectrum); the demo measures a protein (BSA) film live. 0.9.6: Start on the sign-in page takes the highlighted name however it was chosen (mouse, keyboard or assistive tools) and asks for one if none is chosen. LibreIR --demo signs in as Guest with settings and data of its own. 0.9.5: The simulators measure in seconds and show real spectra (a polystyrene test film that goes in for the sample and out for the background, on Harry and Sally); the instrument traffic shows in a bar at the bottom of the window. 0.9.4: Sally's commands as recorded on its cable (high limits up to a third of the laser, automatic gain order, changer moves only when needed); the link adapter's start-up tested on Sally, measurements not yet. Installers for Windows, macOS and Linux.

**Runs on Harry: 2026-12-02 (0.2.0) and 2026-12-08 (0.4.5): connect, Check Signal, background, samples, vent/evacuate; the data match the vendor software's.** Everything else
on Harry is untested on real hardware (Alfie: below), including everything new in 0.3.0 and the multi-user features of 0.4.0 and the
layout and rules of 0.4.1 and the admin/user split of 0.4.3 (tested on the simulator only). The driver follows a recording of the vendor software talking to the
bench and what the vendor software 6.5 (the version on Harry's PC) and 7.0 send to an emulated bench, and was tested against a
built-in simulator. The spectrum calculation matches the vendor software's own on 7 recorded files (5.6e-5 RMS of the maximum).

![LibreIR on the simulator: a polystyrene film, the status dot yellow](docs/libreir.png)

## Alfie, the teaching lab's bench

A third network bench, *Alfie*: a small transmission bench with one source, one detector, a diode
laser and a polystyrene film in its filter wheel (`protocols/alfie.md`).

**Measured on the bench, 2026-12-23:** connect; background and sample at 4 cm⁻¹ (the program ends each measurement on the bench by itself); the check with the built-in film: passed,
largest band shift 0.51 cm⁻¹ (limit 1.0), noise 0.068 %T RMS with 16 scans. Water vapour lines agree with spectra saved by the original software.
**Not measured there:** a certified standard (the built-in film is not one); 2, 8 and 16 cm⁻¹ only with an empty beam, 32 cm⁻¹ and
measuring by time not at all; Check signal follows a recording of the original software, on the simulator only. Since that
day, on the simulator only as well: the Stop button, and bringing the bench to rest after a lost connection or a closed program.

- It works as the others do; what it does not have (aperture, vacuum, gain, other speeds, live view) is not shown.
- It starts with the bench's transmission method: 4 cm⁻¹, 16 scans for the background and for the sample, 4000 to 700 cm⁻¹.
- Connecting only reads the bench's pages. The bench measures its laser with
  every scan; LibreIR takes the wavenumber scale from that, and the film check shows it beside the nominal value.
- *Diagnostics* says in plain words what its warnings mean for the spectra and what to do (source near the end of its
  life, laser calibration due, performance test due).
- *Instrument → Check with the built-in polystyrene…* measures the empty beam and the film, compares the bands with
  certified positions (NIST SRM 1921b) and gives a verdict on band positions, resolution and noise, with advice.
- When a measurement or connection fails there, the bench's own pages are saved in the day's folder (they name the
  instrument: keep them private).

A background now belongs to the bench it was measured on: after a change to another bench, or between the simulator and a
bench, LibreIR asks for a new one (reconnecting to the same bench keeps it). Files record where they were measured, and
opening one from the simulator or another bench says so.

Also: spectrometer files that hold a transmittance spectrum open as %T (they opened as a single channel before).

## New in 0.9.0–0.9.3: Sally through the link adapter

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

## New in 0.8.2: the calculation in methods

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

## New in 0.8.1: zero filling and apodization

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

## New in 0.8.0: processing

![Smoothed spectrum with the peaks picked and labelled](docs/processing.png)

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

## New in 0.7.2 and 0.7.3: command line for the administrator

In administrator mode, Diagnostics has a *Command* box: type one bench command (a name with an optional value, e.g.
`MSR56=4`), press Enter, and the bench's answer appears below with this connection's earlier commands. The command is
sent as typed and not checked, so it is for administrators only: users do not see the box, and Session refuses it for
them (also from the CLI and API). Every command and its answer is written to the session log. Harry and Selene;
Sally's bench takes no text commands. Untested on the real bench (simulator only).

## New in 0.7.0: status dot and Diagnostics

![Diagnostics: one tab per part](docs/diagnostics.png)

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

## New in 0.6.2: Selene test

*Help → Selene test…* runs once, unattended (about 5 minutes), on Selene's computer: the network, the bench
(connect, status, a short background in the sample compartment and, if the detector is cooled, through the
microscope), the microscope's switches and panel, each serial port (to find the stage), the stage (position; if
allowed, a step in X and Y and back, then the joystick), and each camera (its formats and one picture). It saves
one report file (`LibreIR-Selene-test-<date>.json`, with a short `.txt` summary) on the Desktop: e-mail it back.
Only requests LibreIR already sends are used; the stage moves only when allowed. Without the window:
`LibreIRCLI selene-test --moves --out DIR` (no camera).

## New in 0.6.1: Eos's stage and camera (simulator)

Untested on the real stage and camera; *Selene (simulator)* simulates both (a made-up sample that moves with the stage).

- Left panel, *Microscope*: the stage's position, arrows that move it by a chosen step (1 µm to 1 mm), *Go to* X/Y
  and *Joystick* (off: the stage stays where the joystick left it). Moves stay within the stage's travel.
- A *Camera* tab next to *Compare*: the microscope's camera live, a cross in the middle of the view, *Save picture*
  (PNG named after the sample and the stage position).
- The stage's serial port and the camera (any USB video camera or grabber) are chosen in *Connect* (administrator).
- Agents and the command line: `stage` (connect, move, joystick, position); see AGENTS.md.

## New in 0.6.0: Selene and its microscope (simulator)

Selene (a small purged bench with an IR microscope, Eos) joins Harry and Sally. Untested on Selene itself: built from
the bench's instrument files and the original software's requests; *Selene (simulator)* runs without it.

- Pick *Selene* at the top left; the address is asked on Connect (10.10.0.1; *Help → Network set-up*).
- No vacuum controls: Selene is purged with dry air or nitrogen.
- Left panel, *Microscope*: where the beam goes (*Sample compartment* or *Microscope*: the microscope's detector,
  cooled with liquid nitrogen; each needs its own background), *IR* / *Visible* and *Reflection* / *Transmission*
  (the same as the buttons on the microscope's base).
- Not yet: maps.

## New in 0.5.6

- *Help → Harry network set-up*: how to give the computer its fixed address (10.10.0.100) on Windows, macOS and
  Linux. A failed connection to Harry points there.

## New in 0.5.5: Sally's own experiment settings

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

## New in 0.5.4: Sally as it really answers

Corrected from a recording of the original software measuring on Sally:

- Sally's board reports each finished result separately (interferogram, phase, single channel, ratio). LibreIR
  0.5.3 waited for the wrong one and would not have finished a measurement on Sally; it now reads them as they come and
  asks for the background's single channel as the original software does.
- Progress shows the scans actually done.
- The bench's routine replies no longer appear as messages; only faults do.
- Scan start rounded as on Sally (one point off before).
- LibreIR itself is still untested on Sally.

## New in 0.5.3: Sally's set-up file

- Sally's scan start now follows the interferogram peak position in Sally's own set-up file (it had been fixed to an
  older copy's value, 143 points off on Sally).
- Stop before the first scan has finished ends at once with a clear message instead of waiting.
- Untested on Sally itself.

## New in 0.5.2: Sally's sample changer

- **Sample changer** on Sally: when the bench's set-up file has the changer, the right panel shows the sample and
  background positions (background position, 1 to 15). Experiment files bring their positions along. A background
  stays valid when only the sample's position changes.
- Sally's board answers follow the board's own program more closely: LibreIR checks that the board program started,
  waits for an actual result rather than a status flag, and logs the bench's and board's faults (no pressure,
  laser missing, data overrun, resolution too high ...) with plain advice.
- Untested on Sally itself (the link adapter is not built yet).

## New in 0.5.1: more of Sally (simulator)

- Sally's settings as on the original software: all six acquisition modes (single/double sided, normal, fast return,
  forward-backward), the four correlation modes and the phase resolution (16 to 256 cm⁻¹, default 128), with the
  interferogram sizes worked out the same way (checked against 13 recorded runs from 0.25 to 32 cm⁻¹).
- **Check signal** on Sally, as the original software does it (a fast single-scan preview, repeated).
- **Stop** on Sally ends the run after the current scan and keeps the result; **Abort** abandons it.
- Untested on Sally itself (the link adapter is not built yet).

## New in 0.5.0: Sally (simulator)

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

## New in 0.4.8

- Measuring with the sample compartment vented is allowed: it is a choice, not an error. Each
  spectrum keeps the compartment state; when the background was measured at another state than the sample, the
  program says so (water and CO2 bands will not cancel) and suggests a new background.
- **Live view** is a tick box in the right-hand panel (under the scan settings), always at hand.
- Stop and Abort, as before: **Stop** ends the run and keeps the scans so far; **Abort…** (next to Stop while measuring,
  and Measure → Abort) discards the run, so nothing is saved.

## New in 0.4.7

- Experiment files from the vendor software (`.xpm`) open as methods: **Load…** under Method takes them, and the
  administrator imports many at once as lab methods (Admin ▸ Lab methods ▸ **Import experiment files…**).
  Resolution, scans or minutes, range, aperture, source, detector, filters, gains, preamp, velocity, acquisition
  mode, phase resolution and delays are read; values this spectrometer does not offer are left as they were and
  listed. All 20 of Harry's experiment files load completely (Sally's load too, without Sally's own detector,
  aperture and source, until LibreIR drives Sally).

## New in 0.4.6

From the 2026-12-08 run on Harry:
- Gain defaults to automatic and the live view is on by default, as in the vendor software.
- The delay after a device change is the bench's own wait before scanning; repeats keep their interval start to
  start (the bench waits out the rest), as the vendor software does. The delay before measuring is stored in the file.
- After a lost link LibreIR polls less often (5 s up to 40 s) and registers with the bench again before going on;
  status requests never queue up. Check Signal asks for the status once a second instead of four times.
- The bench's message log is shortened in the saved settings.

## New in 0.4.5

- Every sign-in and sign-out starts from the default settings (Current settings back to the defaults, the
  administrator's settings included); they go to the bench with the next measurement, as before.

## New in 0.4.4

- Neutral names throughout: the instrument is listed as Harry (and Harry (simulator)); the bench's own files are
  called spectrometer files and are saved as `.0`. Raw files saved by earlier versions still open (read by content).

## New in 0.4.3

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

## New in 0.4.1

- **Nothing scrolls** at 1536×864 (125 %): the measurement buttons, the background, the scan settings and the sample
  compartment are on the right; method, advanced settings, the bench (administrator) and the simulator's test film
  on a panel on the left that folds away to a thin strip (« / », *View → Hide side panel*, F9).
- **Instrument menu** at the top left: *Files only* at the start, a spectrometer (then press *Connect*), or the *Simulator*, ready at once (which spectrometer it plays: left panel, *Simulator*). The last choice is selected again at the next start, not connected. A red **SIMULATOR** banner shows while the simulator is in use.
- **Scans or time** can change without a new background; resolution, range, aperture and the other settings of the
  spectral axis still need one.
- **Vented sample compartment:** see 0.4.8 (measuring vented is allowed).

## New in 0.4.0: several users on one instrument

For a shared instrument with many users (untested on Harry; tested with the simulator):

- **Sign in.** The program starts with *Who is measuring?*: the last user, when, and their notes; one search box
  over the user list (type *and* or *ohl*), then **Start**. No password for users. **New user…** asks for a name and
  a group; names that look like one already in the list (any case or accents, a shared word or start, initials,
  a typo: *Andy*, *andy*, *CA Ohlin*) are offered first (*Is this you?*), so one person keeps one folder. The same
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

## New in 0.3.3

- Fixes from a review on the simulator: Enter in the Abort question keeps measuring; the Operator box no longer saves
  every keystroke as a new operator; Compare wraps its list instead of widening the window past the screen;
  Settings ▸ Data folder takes effect; the sample name follows changes made by agents; clearer messages.

## New in 0.3.1

- Plainer wording throughout the window (no development notes in the interface; test status is here and in
  Help ▸ About). The Vacuum controls sit right below Measure, and the Advanced settings show long names in full.

## New in 0.3.0 (all untested on Harry)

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

## Install with apt

On Debian 13 and Ubuntu 24.04 the simplest way is the APT repository, which also brings updates with
`sudo apt upgrade`:

```
sudo apt install -y curl
sudo install -d -m 0755 /etc/apt/keyrings
sudo curl -fsSL https://ohlincha.github.io/apt/ohlincha.gpg -o /etc/apt/keyrings/ohlincha.gpg
echo "deb [signed-by=/etc/apt/keyrings/ohlincha.gpg] https://ohlincha.github.io/apt trixie main" \
  | sudo tee /etc/apt/sources.list.d/ohlincha.list
sudo apt update && sudo apt install libreir
```

On Ubuntu 24.04 write `noble` instead of `trixie`.

## Using it

0. Sign in: pick your name and press Start (see *New in 0.4.0*).
1. Connect this computer to the bench with an Ethernet cable and give the computer the fixed address 10.10.0.100, mask
   255.255.255.0 (the bench is 10.10.0.1; step by step for Windows, macOS and Linux: *Help → Harry network set-up*).
   Close the vendor software.
2. Pick Harry at the top left and press **Connect**. (Sally: see *New in 0.5.0*.)

**Without an instrument:** pick *Simulator* at the top left, or start *LibreIR (simulator, no instrument)*
(`LibreIR --demo`: the simulator, and a background and a sample once you sign in). The simulator behaves like the bench (vacuum, scans, timings) and has a polystyrene test film:
take it out for the background, put it in for the sample (*Test film in the beam* on the left panel).
3. Measure a background with the empty beam, then put the sample in and press **Measure**.
4. Everything is saved in `~/LibreIR/<user>/<date>/` (the data folder is set in the admin window): the bench's own file (`.0`, opens in the vendor software), the spectrum
   as CSV and JCAMP-DX, the single channel, and a sidecar with all settings; a `log.csv` lists the day.

**Baseline** (next to A / %T): *Rubberband* (automatic, stretched under the spectrum) or *Your own points* (click
where the spectrum should be zero; Done shows the result). The raw data are always kept; with a baseline chosen, each
measurement is also saved corrected (`_baseline_corrected.csv`).

**Compare** (third tab): add the result or open files (spectrometer, JCAMP-DX, CSV; several at once); one chip per spectrum
(✕ removes it); *Offset* stacks them apart; *Save all as CSV*. A / %T and the baseline apply to all.

**Zoom:** drag a box; Ctrl+wheel or + / − for the cm⁻¹ axis; the wheel stretches the y axis (0 stays put); a touchpad
pinch; double-click or 0 shows everything.

Settings: resolution 4 or 2 cm⁻¹ (the values the vendor software was seen to send), scans 1–1000 or minutes, aperture (the bench's
list), and the range shown; the rest under *Advanced settings…* (see above). A background is needed again when a
setting it depends on changes (not for the number of scans or the time, nor the sample's own gain, preamp, repeats or
live view). Vacuum: vent or evacuate the sample compartment on the right panel; measuring waits until it is evacuated;
the bench only as the administrator (left panel).

## For agents and scripts

`LibreIRCLI` prints JSON. `LibreIRCLI measure --host sim --name film --out film.csv` runs a whole measurement on the
simulator; `LibreIRCLI --remote state` reads the running program's session. See [AGENTS.md](AGENTS.md).

## Safety

- LibreIR sends only requests the vendor software was seen to send (checked right before each one), with each value from the
  bench's lists or among those the vendor software sent. The vendor software's *Abort* (`BRK=1`, whose answer crashed the vendor software on Harry) is sent only
  when the operator chooses *Measure → Abort* and confirms; *Stop* is the normal way. Nothing from the vendor software's service,
  diagnostics, alignment or direct-command pages is ever sent.
- Sally: LibreIR sends the commands the original software was seen to send, in its order, with values from the bench's
  own lists.
- Nothing is sent without an action by the operator (or an agent acting for them).

Author: C. André Ohlin, Umeå University.

License: MIT. The bundled fonts (Inter, JetBrains Mono) are under the SIL Open Font License 1.1.

Not affiliated with or endorsed by any instrument manufacturer; product names are used only to state compatibility.
