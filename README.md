# LibreIR

Open software for FTIR spectrometers. It measures background and sample, calculates the spectrum from the interferograms, and saves
every measurement in files that other programs can read.

![LibreIR: a protein film measured on the simulator](docs/libreir.png)

## Install

**[Download the latest release](https://github.com/ohlincha/libreir/releases/latest)**

| System | File |
|---|---|
| Windows (64-bit) | `LibreIR-…-Windows-x64-Setup.exe` |
| macOS | `LibreIR-…-macOS-universal.dmg` |
| Debian 13, Ubuntu 24.04 | the `.deb` with your system in its name, or `sudo apt install libreir` from the [APT repository](https://ohlincha.github.io/apt) |

To try the program without a spectrometer, start *LibreIR (simulator, no instrument)*, or choose *Simulator* in the instrument menu at the top left.

At the start the instrument menu selects Harry or Alfie if one answers at the network address (LibreIR reads the bench's first page, nothing else, and does not connect); otherwise the instrument chosen last. Selene chosen last stays selected when Harry's pages answer (Selene's are the same).

## Instruments

LibreIR calls each spectrometer by a name:

| Name | Spectrometer | Connection |
|---|---|---|
| **Harry** | Vacuum bench | Ethernet |
| **Sally** | Older vacuum bench, with sample changer | USB, through a [link adapter](firmware/link-adapter/BUILD.md) that you build |
| **Selene** | Small purged bench, with the IR microscope **Eos** | Ethernet |
| **Alfie** | Small transmission bench with a polystyrene film inside | Ethernet |

What is special about each one: [docs/benches.md](docs/benches.md).

## Measure

1. **Sign in**: choose your name and press **Start**. There is no password for users.
2. **Connect**: choose the spectrometer at the top left and press **Connect**. Close the manufacturer's software first. For Harry, the
   computer needs a fixed network address: *Help ▸ Harry network set-up* shows how.
3. **Background**: leave the beam empty and press **Measure background**. LibreIR asks for a new background when you change the bench
   or a setting that the background depends on.
4. **Sample**: put it in, type its name and press **Measure**. On a vacuum bench, evacuate the sample compartment first.

**Check signal** shows the interferogram and how close it is to the detector's limit. **Stop** ends a measurement early.

Everything is saved in `LibreIR/<user>/<date>/` in your home folder: the spectrum as CSV and JCAMP-DX, the raw data, the single channel
and all settings. The administrator can choose another data folder.

## Work with spectra

- **A** and **%T** switch between absorbance and transmittance.
- **Baseline** subtracts an automatic baseline, or one through points that you click.
- **Processing** smooths, normalises, takes derivatives and finds peaks.
- **Compare** shows several spectra together, from LibreIR or from other files (spectrometer files, JCAMP-DX, CSV).

The raw data are never changed. Details: [docs/spectra.md](docs/spectra.md).

## Several users, one spectrometer

Each user has a folder and methods of their own. The administrator signs in with a password and sees the usage log, manages users, and
is the only one who can vent the whole bench. Details: [docs/shared-instrument.md](docs/shared-instrument.md).

## What has been tried

| | On the spectrometer | On the simulator only |
|---|---|---|
| Harry | Connect, check signal, background, sample, vent and evacuate | Everything else, such as repeats and most advanced settings |
| Sally | Start-up through the link adapter; scans of background and sample with the adapter's test program | Measuring from the window |
| Selene and Eos | | Everything |
| Alfie | Connect, check signal, background and sample at 4 cm⁻¹, stop, check with the built-in film | Recovery after a lost connection; what is new in 0.11.1 |

Alfie's resolution of 32 cm⁻¹ and measuring by time have not been tried on it, nor has a certified standard.

## Safety

- LibreIR sends only requests that the manufacturer's software was seen to send, with values from the bench's own lists. The
  exception is the administrator's *Command* box in *Diagnostics*: it sends what you type, unchecked.
- *Measure ▸ Abort* made the manufacturer's software crash on Harry. LibreIR asks before it sends it. Use **Stop**.

## From the command line

`LibreIRCLI` prints JSON. A whole measurement on the simulator, and the state of the open window:

```
LibreIRCLI measure --host sim --name film --out film.csv
LibreIRCLI --remote state
```

All commands, also for AI assistants: [AGENTS.md](AGENTS.md).

## Build

Qt 6.2 or later (with Qt SerialPort) and CMake 3.21 or later:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build
```

[What is new](CHANGELOG.md) · Protocols: [Harry](protocols/harry.md), [Sally](protocols/sally.md), [Alfie](protocols/alfie.md),
[microscope stage](protocols/mcl-stage.md)

C. André Ohlin, Umeå University. MIT licence. The bundled fonts (Inter, JetBrains Mono) are under the SIL Open Font License 1.1.

Not affiliated with or endorsed by any instrument manufacturer; product names are used only to state compatibility.
