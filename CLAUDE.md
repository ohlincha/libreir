# LibreIR

One open program for the lab's FTIR benches: Harry (Ethernet/HTTP) and Sally (interface board over a
transputer link; simulator only until the USB link adapter exists). C++17/Qt6 (0.4.8): `src/core` (spectrometer files, experiment files (.xpm) as methods (`experiment.cpp`; `LIBREIR_XPM_DIR` tests real ones), the FT, the Harry driver over HTTP
with its allowlist and simulator, Session, local API, users/usage log/methods), `src/cli` (LibreIRCLI, JSON), `src/gui` (layout and theme from
LibreUVVis). Protocol in `protocols/harry.md`; agent usage in `AGENTS.md`; planning notes in `../ftir/`.

- Build/test: `source ~/opt/libreraman-env.sh`, `cmake -S . -B ~/opt/build-libreir -G Ninja`,
  `cmake --build ~/opt/build-libreir`, `ctest --test-dir ~/opt/build-libreir`. `test_ft` checks the FT against the
  private spectrometer files when they are on this machine (`LIBREIR_SPEC_FILES`), and skips otherwise.
- Never send a request the vendor software was not seen to send (`harry::checkRequest`: Harry's capture and the vendor software 6.5/7.0 against
  the emulator); BRK=1 (Abort; its answer crashed the vendor software on Harry) only as the operator's explicit Abort; nothing
  without the operator's action. The one exception: the administrator's command line (0.7.2, Diagnostics → Command;
  Session `direct`, admin only, every command in the session log) sends `cmd.htm?WRK=8&UNI=<NAME>%3d<value>` as typed
  (`harry::directRequest`, `HarryDriver::directCommand`), as the vendor software's own direct-command entry does. Untested on the real bench: say so in README.md and one "Tested with" line in About. Request golden tests: `tests/test_requests.cpp`
  (parameter strings only).
- Raw captures and recorded spectrometer files stay private (niobium `~/LibreTap-from-laptop/`); never publish them or the vendor's documents.
- `LibreIRCLI emulate --http PORT [--pages DIR]` serves the simulator as a real HTTP bench (for running the vendor software in a VM
  against it); pages recorded from Harry (cfg.htm ...) stay private and are passed with `--pages`.
- Screenshots: `QT_SCALE_FACTOR=1.25 LIBREIR_SHOT=x.png,12[,1229x630[,advanced]] LibreIR --demo --settings S --data-root D`
  under `xvfb-run -s "-screen 0 1536x864x24"` (selenium's display; `advanced` also saves the dialog as x-advanced.png).
- Multi-user (0.4.0, Harry is a shared platform instrument): sign-in page, `<data>/users.json`, files in
  `<data>/<user>/<date>/`, methods in `<data>/<user>/methods/` and `<data>/methods/` (lab, admin only), usage log
  `<data>/logs/usage.csv` + one session log per sign-in in `<data>/logs/sessions/`, admin password (PBKDF2) in
  `<data>/admin.json`. Admin-only things are hidden for users, not greyed out; bench vent/evacuate and the admin-only settings
  (`Session::adminSettings()`: source, beamsplitter, filter, velocity, data limits, gains, preamps, filters, wait for,
  trigger, acquisition, correlation, phase resolution, delay after device change) are refused by Session itself unless
  admin while a user is signed in (GUI, API, CLI); a lab method applies them for users; users' own methods store the
  user settings only. In admin mode admin-only controls have a violet left border and an "Admin" tag (`adminAccent`).
  Session log entries are graded by `usage::level` (green/orange/red). Screenshot modes: see the top of `src/gui/main.cpp`
  (`LIBREIR_SHOT_USER=<folder>|admin`, `admin[:tab]`, `newuser:NAME`, `warn`, `usermenu`, `methods`).
- Sally (0.5.0, branch sally-driver until released): `src/core/bench.h` (one interface; HarryBench wraps the Harry
  driver), `sally.h` (owner's board files read at connect, never shipped; option lists, boot, tags, BoardSimulator),
  `sallybench.h` (rounds in the recorded order, `tests/test_sally.cpp` order test), `sallylink.h` (USB adapter frames).
  Protocol in `protocols/sally.md`; private notes and VM captures in `../vendor-private/sally-20261208/`.
  0.9.0: the board path is replaced by the link adapter v2 (`firmware/link-adapter/`): `sallywire.h` (`AdapterWire`
  USB frames, `WireSimulator`, `SallyWireBench` deriving SallyBench for lists/codes/geometry: the text dialogue
  C8 text 0D → 00 → A8 → STA/status/ANS, E0 78 scans, E0/LSO/SCL=2000 at the end, co-added sweeps → `singleChannel`);
  `makeSallyBench` builds it ("sally" tries every USB serial port, "sally:PORT" one). 0.9.1: all modes, half laser
  and automatic gain (values from the card-era recordings; the cable's dialogue recorded for DD/full laser/fixed gain
  only). Vent/evacuate: on the bench itself (Andy), never from LibreIR. `tests/test_sallywire.cpp` holds the recorded
  settings and order.
- Selene (0.6.0, simulator only): the Harry HTTP driver with `BenchModel::Selene` (own lists, CHN 0 sample
  compartment / 1 microscope with DTC 0x4060, ITC=0, no vacuum, no check signal; microscope MOT56/MSR56 via
  `harry::microscopeRequest`); host `selene@<addr>` / `selene-sim`; `tests/test_selene.cpp` holds the VM-recorded request.
  0.6.1: stage `src/core/mclstage.h` (serial, allowlist `mcl::checkCommand`, simulator; Session `stage`; `protocols/mcl-stage.md`),
  camera `src/gui/cameraview.h` (Qt Multimedia, optional at build; simulated picture follows the stage); Camera tab;
  stage port + camera chosen in Connect (settings `selene/stage`, `selene/camera`). Screenshot mode `camera`.
  0.6.2: Selene test (`src/core/selenetest.h`, Help → Selene test…, `LibreIRCLI selene-test`; temporary, for Janice's
  unattended run; report JSON with traffic log + camera pictures; screenshot mode `selenetest`).
  0.7.0: health (`src/core/health.h`: diag.htm/msg.htm rows, Harry's vacuum codes and Sally's fault texts mapped to
  grey/green/yellow/red per part; unknown results shown raw as yellow), `Bench::healthReport/checkHealth/setSimFault`,
  Session `health` (check=true re-reads msg.htm + diag.htm, both in the connect) and `sim fault=`; status dot = the
  header pill (click: `src/gui/healthdialog.h`); screenshot mode `health[:warning|error]`; `tests/test_health.cpp`.
  0.7.1: code-review fixes (`notes/review-2026-12-10.md`): Diagnostics not modal, errors and long lists inside it;
  the window keeps 1229x630 at 125 % after sign-in (`MainWindow::showPage`: the hidden page's stale minimum grew it).
  0.8.0: processing (`src/core/processing.h`: Savitzky-Golay smooth → normalise → derivative, peaks; after the
  baseline, Result and Compare; Session `process`, `state.processing.peak_list`; chip "Processing: …" on the title row
  (no room on the tab row at 1536x864); screenshot mode `processing[:deriv|compare|T|menu]`; `tests/test_processing.cpp`).
  0.8.1: review fixes (`notes/review-2026-12-10.md` "0.8.0 review"; ordinate `processed`, per-segment processing,
  propagated noise); FT options `FtOptions` (ft.h: ZFF 1/2/4/8, apodization; defaults byte-identical) in Session
  (`set zero_filling/apodization`, `state.calculation`, `applyFt` recomputes from kept `.0` bytes; never sent).
  0.8.2: zero_filling/apodization in methods (Session `method_save/load`, `matches_settings`; .xpm ZFF, APF B3 → bh3,
  other APF codes left out); derivative labels dA/d(cm⁻¹); `test_ft` also checks ZFF 4/8 and prints the other windows. Review fixes
  ("0.8.1 review"): result keeps its background (`m_resultBg*`), `Run::ft`, single-sided window at ZPD, `m_measured`.
  Plan: `notes/selene-eos-plan.md`; private notes `../vendor-private/selene-eos-20261209/`. Next: maps (move + measure grid), camera µm-per-pixel calibration (click to move).
- Every program has an offline simulator and an About naming C. André Ohlin, Umeå University.
- No scrolling: the window fits at 1536x864 (125 %) as in LibreUVVis: permanent right panel (measure buttons, sample,
  immediate settings, sample compartment), collapsible left panel (F9) or menus for the rest; lists/logs scroll in their box.
- Window text is plain, neutral lab language: no vendor software names, recordings, protocol codes, nicknames other than the instrument names (Harry, Sally, Selene, Eos), test dates or
  dev notes (only the traffic log is technical).
