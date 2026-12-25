# Spectra: files, calculation, processing

## What is saved

Each measurement saves the bench's raw file (`.0`), the spectrum as CSV and JCAMP-DX, the single channel, and a file with all settings.
`log.csv` lists the day's measurements. Files record on which bench, or on the simulator, they were measured.

## Calculation

LibreIR calculates the spectrum from the interferogram. *Advanced settings…* has:

- **Zero filling**: 1, 2, 4 or 8. Default: 2.
- **Apodization**: Blackman-Harris 3-term (default) or 4-term, Happ-Genzel, triangular, boxcar.

Nothing of this is sent to the bench: a change recalculates the last background and sample, and an opened spectrometer file, from their
interferograms.

## Baseline

- **Rubberband**: automatic, stretched under the spectrum.
- **Your own points**: click where the spectrum should be zero, then *Done*.

With a baseline chosen, each measurement is also saved corrected, as `<name>_baseline_corrected.csv`.

## Processing

![Smoothed spectrum with its peaks marked](processing.png)

The steps are applied after the baseline, in this order, to the result and to every spectrum in *Compare*:

1. **Smooth**: Savitzky-Golay over 5, 9, 15 or 25 points, order 2 or 4.
2. **Normalise** (absorbance only): total area 1; maximum 1; minimum 0 and maximum 1; area between two wavenumbers 1; or the mean
   between two wavenumbers set to 0.
3. **Derivative** (absorbance only): first or second, per cm⁻¹. It uses the smoothing window, or 9 points when smoothing is off.
4. **Peaks**: bands that stand out from the noise by more than a threshold (default: signal-to-noise 10). Copy the list or save it as CSV.

Saved files record the steps. While processing is on, each measurement also saves `<name>_processed.csv`.

## Compare

Add the result or open files, several at once. The cross on a spectrum's label removes it. *Offset* sets the spectra apart, with a step and
an angle that you can type. *Save all as CSV* saves them together. The baseline, processing and A / %T apply to all.

## Zoom

Drag a box. The wheel stretches the vertical axis; Ctrl+wheel, `+` and `−` change the wavenumber axis. Double-click, or press 0, to show everything.
