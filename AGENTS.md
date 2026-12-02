# LibreIR for AI agents

LibreIR's session is driven by JSON commands. Use the running program's session when the operator has the window
open (`LibreIRCLI --remote ...`), or a headless one (`LibreIRCLI serve`), or a one-shot in-process session.

## Rules

1. The operator decides what is measured. Don't vent or evacuate, or measure, unless asked.
2. LibreIR refuses requests OPUS was not seen to send; don't try to work around it. There is no Abort, only `stop`.
3. Only a first run on Harry so far (2026-12-02: connect, background, samples, vacuum): report results as tests.

## One-shot

```
LibreIRCLI measure --host sim --name film --out film.csv     # simulator: background, then the sample
LibreIRCLI open run.0                                        # an OPUS file as a spectrum (computed from its interferogram)
LibreIRCLI convert run.0 run.jdx
```

## Session commands

| Command | Arguments | Notes |
|---|---|---|
| `state` | | connection, bench status (state, scans left, vacuum, pressures), settings, background, last result |
| `connect` | `host` (10.10.0.1 or `sim`) | a job |
| `set` | `resolution` (4, 2), `scans` (1–1000), `aperture_mm` (8, 4), `low`, `high`, `ordinate` (A, %T) | a background measured with other settings must be redone |
| `background` | [`name`] | the empty beam; a job; autosaved |
| `measure` | [`name`] | the sample against the background; a job; autosaved as `<name>_NNN` |
| `stop` | | OPUS's Stop |
| `vacuum` | `part` (sample, bench), `action` (vent, evacuate) | a job |
| `baseline` | `method` (none, rubberband, points), [`points` (list or "3800,1800")], [`add`], [`remove`], [`clear`] | corrects what is shown (A, %T); raw data kept; with a baseline set, measurements also save `_baseline_corrected.csv` |
| `compare` | `add` (result or a file path), `remove` (index), `clear`, `offset` (true/false), `save` (path.csv) | the Compare tab: spectra side by side in the chosen ordinate, baseline applied |
| `spectrum` | [`points`] | what is shown (baseline-corrected if set) |
| `open` / `save` | `path` | OPUS, JCAMP-DX or CSV / CSV or JCAMP-DX |
| `operator`, `sample` | `name` | |
| `sim` | `sample` (true/false) | the simulator's test film in or out |
| `log` | [`since`] | every request and answer |
| `wait` | | until the job is done |

With `--remote`, job commands wait until they finish.
