# LibreIR for AI agents

LibreIR's session is driven by JSON commands. Use the running program's session when the operator has the window
open (`LibreIRCLI --remote ...`), or a headless one (`LibreIRCLI serve`), or a one-shot in-process session.

## Rules

1. The operator decides what is measured. Don't vent or evacuate, or measure, unless asked.
2. LibreIR refuses requests the vendor software was not seen to send; don't try to work around it. Use `stop` (keeps the scans so
   far). `abort` (the vendor software's Abort, BRK=1: its answer crashed the vendor software on Harry) only when the operator explicitly asks for it.
3. The instrument is shared: the program has a signed-in user (`state.user`). While nobody is signed in, measuring,
   Check signal and vacuum are refused. Venting or evacuating the **bench** needs the administrator (`admin` with the
   password, which only the administrator knows; `--admin-password` for a one-shot); never ask a user for it.
   The sample compartment is the user's. Lab methods (`<data>/methods/`) are saved by the administrator only.
   `background` and `measure` are refused while the sample compartment is vented or venting ("The sample compartment
   is vented. Evacuate it before measuring."); `check_signal` is allowed. Evacuate only when the operator asks.
4. Tried on Harry: connect, background, samples, vacuum, with the default settings.
   Everything else, including all of 0.3.0's settings, Check signal, live view and repeats, is untested on the bench.

## Design rule (window)

Nothing in the window needs scrolling at 1536×864 (125 %): measurement buttons and immediate settings on the
permanent right panel, everything else on the collapsible left panel (F9) or behind menus and buttons; only long
lists and logs scroll inside their own box. Check user and admin views, dark and light, at that size.

## One-shot

```
LibreIRCLI measure --host sim --name film --out film.csv     # simulator: background, then the sample
LibreIRCLI open run.0                                        # a spectrometer file as a spectrum (computed from its interferogram)
LibreIRCLI convert run.0 run.jdx
```

## The window (0.11.3)

With the program open, every control and menu entry has a command, its part of the window and its caption (`panel.measure`, `file.save-as`):

- `LibreIRCLI --remote commands [TEXT]`: all of them (or those with TEXT in the name) with value, limits, unit, choices.
- `LibreIRCLI --remote NAME [VALUE]`: without a value tells it, with one sets it; a button or menu entry is pressed.
- `window` (page, message, open question), `page NAME`, `answer CHOICE|FILE|TEXT|close`, `picture FILE.png [--replace]`, `simulator on|off`, `quit`.
- A dialog or question comes back as `question` with its `choices`; answer it with a second call, or give `--answer CHOICE` at once.
- Exit code: 0 done, 1 refused (`error` says why) or a question is open, 2 wrong call or no program answers.
- The session's rules hold. Who was signed in from outside can use the simulator only; for a real spectrometer someone signs in at the window. Refused at a real spectrometer: connect, measure, background, Check signal, self-test, vacuum, film check, microscope, stage, direct command, Selene test. The first administrator password is set at the window, with the simulator as well. A password given from outside counts as signing in from outside. The question before the automatic sign-out is answered at the window; with the simulator it can be answered from outside, and the user then counts as signed in from outside.

## Session commands

| Command | Arguments | Notes |
|---|---|---|
| `state` | | connection, bench status (state, scans left, vacuum, pressures), settings, background, last result |
| `connect` | `host` (10.10.0.1: Harry or Alfie, the bench says which; or `sim`; `selene@10.10.0.1`, `alfie@10.10.0.1`, `selene-sim`, `alfie-sim`, `sally`, `sally-sim`) | a job |
| `set` | `resolution` (4, 2), `scans` (1–1000) or `minutes` (0.1–600; 0 = scans), `aperture_mm` / `aperture_um` (the bench's list), `low`, `high`, `ordinate` (A, %T), `live_view` (true/false) | a background measured with other settings must be redone (not for scans or minutes, nor the sample's own gain, preamp, repeats, live view) |
| `set` (calculation) | `zero_filling` (1, 2, 4, 8; default 2), `apodization` (bh3 default, bh4, happ-genzel, triangular, nb-weak, nb-medium, nb-strong, boxcar), `phase` (magnitude default, mertz: double-sided sweeps) | LibreIR's own FT (`state.calculation`), never sent to the bench; the last background and sample (Harry, Selene) and an opened spectrometer file are computed again from their interferograms, so nothing needs measuring again; recorded in the files' metadata (`zero_filling`, `apodization`, `phase_correction`) |
| `set` (advanced) | `source`, `filter`, `detector` (e.g. `0x4040`), `beamsplitter`, `velocity` (10, 20 ...), `gain_sample`, `gain_background` (1, 2, 4, 8, 16, -1 auto), `preamp_sample`, `preamp_background` (0–3), `high_pass` (0, 1), `low_pass` (5, 10, 20, 40, 80), `wanted_high`, `wanted_low`, `phase_resolution` (16, 32), `delay_device`, `delay_measure` (s), `wait_ready`, `trigger`, `acquisition` (DD, SD, DN), `correlation` (0, 8, 44, 512), `repeat` (1–100), `repeat_delay` (s) | codes and names: `state` → `capabilities.choices` (the bench's lists); defaults = the vendor software on Harry. While a user is signed in, only `detector`, `delay_measure`, `repeat`, `repeat_delay` are the user's; the rest are refused unless `admin` (a lab method applies them) |
| `background` | [`name`] | belongs to the bench it was measured on: with another one (or the simulator) it goes, and `state.background.other_bench` says where it was from; the empty beam; a job; autosaved |
| `measure` | [`name`] | the sample against the background (`repeat` times, one file each); a job; autosaved as `<name>_NNN` |
| `stop` | | The vendor software's Stop: ends the run and keeps the scans so far; also leaves Check signal |
| `abort` | `confirm` (true) | The vendor software's Abort: discards the run. Only when the operator asks |
| `check_signal` | [`count`] | one-scan previews until `stop` (or `count` of them); `state.check_signal` has the peak amplitude; a job |
| `vacuum` | `part` (sample, bench), `action` (vent, evacuate) | a job; `bench` only for the administrator |
| `film_check` | | benches with a polystyrene film in their filter wheel (`capabilities.film_check`; the alfie bench): the empty beam, then the film, 16 scans at 4 cm-1; `state.film_check` has `level`, `verdict`, `advice`, the bands' shifts, resolution and noise, `laser_measured` beside the nominal `laser_wavenumber`; the operator's background and settings are kept; a job. Only when the operator asks |
| `microscope` | `set` (ir, vis, refl, trans) or `read` (panel, light) | Selene's microscope (a job); `state.microscope` shows the last |
| `stage` | `connect` (port or `sim`, optional `ini`), `disconnect`, `x`/`y` or `dx`/`dy` (µm), `joystick` | Eos's motorised stage on its own serial port; answers the position (`moving` until it arrives); untested on the real stage |
| `admin` | `password`, or `off` (true) | the administrator's rights for this session (bench vacuum, lab methods) |
| `methods` | | the signed-in user's methods and the lab's (name, note, path, settings) |
| `method_save` | `name`, [`note`], [`lab` (true, administrator)], [`path`], [`replace` (true)] | the current settings as a method (`<data>/<user>/methods/<name>.json` by default), with `zero_filling`, `apodization` and `phase` (set again by `method_load`) |
| `method_load` | `name` or `path` | applies a method's settings (validated like `set`) |
| `baseline` | `method` (none, rubberband, points), [`points` (list or "3800,1800")], [`add`], [`remove`], [`clear`] | corrects what is shown (A, %T); raw data kept; with a baseline set, measurements also save `_baseline_corrected.csv` |
| `process` | [`smooth` (0, or odd 5–51 points)], [`order` (2, 3, 4; 2 and 3 smooth alike)], [`normalise` (none, area, max, minmax, region, offset)], [`region` ("1800,1500" cm-1)], [`derivative` (0, 1, 2)], [`peaks` (true/false)], [`snr` (1–1000, default 10)], [`clear` (true)], [`save_peaks` (path.csv), `source` (result, compare)] | processing of what is shown, after the baseline: Savitzky-Golay smoothing → normalisation (area: total area 1; max: maximum 1; minmax: 0 to 1; region: area between the two wavenumbers 1; offset: mean between them 0) → derivative (Savitzky-Golay over the smoothing window, 9 points if off; per cm-1) → peaks (prominence > snr × noise; maxima in A, minima in %T and 2nd derivative; none on a 1st derivative). Normalise and derivative in A only; values of the wrong type are refused. Steps that cannot apply (uneven wavenumbers, too few points, a region without measured points) say why in `meta.processing`; missing values split the spectrum into parts. Files saved after normalising or differentiating open again as ordinate `processed` (never converted or processed again). Raw data kept; also applied to every spectrum in `compare`; `state.processing` has the settings and `peak_list` ([{x, y, snr}]); saved files record the steps (`# processing:` / `##$PROCESSING=`) and peaks; measurements also save `_processed.csv`. `save_peaks` with `source=compare`: comment lines first, then one table `spectrum,wavenumber_cm-1,height,height_label,snr` (heights without the display offset; an error if no peaks were picked). Smoothing needs evenly spaced wavenumbers too |
| `compare` | `add` (result or a file path), `remove` (index), `clear`, `offset` (true/false), `save` (path.csv) | the Compare tab: spectra side by side in the chosen ordinate, baseline and processing applied |
| `spectrum` | [`points`] | what is shown (baseline-corrected and processed if set; `meta.processing`, `meta.peaks`) |
| `open` / `save` | `path` | (`open` answers a `note` when the file was measured on the simulator or on another bench than the connected one) spectrometer, JCAMP-DX or CSV / CSV or JCAMP-DX. A CSV with several data columns: each its own spectrum, all added to `compare` (`compare`: true); `spectra` (names), `listed` (other quantities, not shown), `notes` (left out, converted), `text` (what the window says) |
| `operator`, `sample` | `name` | `operator`: files go to `<data>/<operator>/<date>/`; refused while the program has a signed-in user |
| `health` | [`check` (true)] | the bench's health (also `state.health`): `level` grey/green/yellow/red, `parts` (source, laser, interferometer, ...: state, values, advice); `check` reads it from the bench again (a job) |
| `sim` | `sample` (true/false), `fault` (none, warning, error) | the simulator's test film in or out; a simulated warning or fault (a job: the health is read again) |
| `log` | [`since`] | every request and answer |
| `wait` | | until the job is done |

With `--remote`, job commands (also `health` with `check` and `sim` with `fault`) wait until they finish (`check_signal` without `count` runs until a `stop`; in a
one-shot `LibreIRCLI check_signal` it makes 3 previews).
