# The spectrometers

## Status and diagnostics

The dot in the top bar shows the health of the bench: grey is not connected, green is good, yellow is a warning, red is a fault. Click it to
open *Diagnostics*: one tab per part, with what the bench reports and what to do. *Check again* reads the report again.

![Diagnostics: one tab per part](diagnostics.png)

A yellow *Unknown* means that the bench reported something LibreIR does not know the meaning of.

In administrator mode, *Diagnostics* also has a *Command* box for Harry and Selene. It sends what you type to the bench without
checking it. Every command and its answer is logged.

## Harry

The bench has the address 10.10.0.1. Give the computer 10.10.0.100 with mask 255.255.255.0. Resolution: 2 or 4 cm⁻¹. A measurement
waits until the sample compartment is evacuated.

## Sally

A small USB adapter that you build takes the place of the old interface card: [parts, wiring and firmware](../firmware/link-adapter/BUILD.md).
Plug Sally's cable into it, choose *Sally* and press *Connect*. LibreIR finds the adapter on any USB port.

- LibreIR reads the lists and the laser from Sally's own set-up file. It does not come with LibreIR.
- Vent and evacuate with the bench's own controls.
- After each reply of the bench, LibreIR pauses for at least 12 ms, as the original software does. The environment variable
  `LIBREIR_SALLY_GAP_MS` can only make the pause longer.

## Selene and the microscope Eos

Selene is purged, so there are no vacuum controls. The *Microscope* part of the left panel chooses where the beam goes (sample
compartment or microscope; each needs its own background), and moves the stage. The *Camera* tab shows the microscope's camera and
saves pictures. Maps are not available.

*Help ▸ Selene test…* checks the bench, microscope, stage and camera once, in about 5 minutes, and writes one report file.
The stage moves only if you allow it.

## Alfie

- The usual method is set at the start: 4 cm⁻¹, 16 scans, 4000 to 700 cm⁻¹. Resolutions: 2, 4, 8, 16 and 32 cm⁻¹.
- The bench measures its laser with every scan. LibreIR takes the wavenumber scale from that.
- *Instrument ▸ Check with the built-in polystyrene…* measures the empty beam and the film inside the bench, compares the bands with
  certified positions (NIST SRM 1921b), and gives a verdict on band positions, resolution and noise. The built-in film is not itself a
  certified standard.
- When something goes wrong, the bench's own pages are saved in the day's folder. They name the instrument: keep them private.
