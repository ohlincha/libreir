# LibreIR

One open program for the lab's Bruker FTIR benches: the VERTEX 80v ("Harry", Ethernet/HTTP) now, the IFS 66v/S
("Sally", Bruker interface card) later. C++17/Qt6 (0.4.3): `src/core` (OPUS files, the FT, the VERTEX driver over HTTP
with its allowlist and simulator, Session, local API, users/usage log/methods), `src/cli` (LibreIRCLI, JSON), `src/gui` (layout and theme from
LibreUVVis). Protocol in `protocols/bruker-vertex-80v.md`; agent usage in `AGENTS.md`; planning notes in `../ftir/`.

- Build/test: `source ~/opt/libreraman-env.sh`, `cmake -S . -B ~/opt/build-libreir -G Ninja`,
  `cmake --build ~/opt/build-libreir`, `ctest --test-dir ~/opt/build-libreir`. `test_ft` checks the FT against the
  private OPUS files when they are on this machine (`LIBREIR_OPUS_FILES`), and skips otherwise.
- Never send a request OPUS was not seen to send (`vertex::checkRequest`: Harry's capture and OPUS 6.5/7.0 against
  the emulator); BRK=1 (Abort; its answer crashed OPUS on Harry) only as the operator's explicit Abort; nothing
  without the operator's action. Untested on the real bench: say so in README.md and one "Tested with" line in About. Request golden tests: `tests/test_requests.cpp`
  (parameter strings only).
- Raw captures and OPUS files stay private (niobium `~/LibreTap-from-laptop/`); never publish them or Bruker's documents.
- `LibreIRCLI emulate --http PORT [--pages DIR]` serves the simulator as a real HTTP bench (for running OPUS in a VM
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
  user settings only. In admin mode admin-only controls have a blue left border and an "Admin" tag (`adminAccent`).
  Session log entries are graded by `usage::level` (green/orange/red). Screenshot modes: see the top of `src/gui/main.cpp`
  (`LIBREIR_SHOT_USER=<folder>|admin`, `admin[:tab]`, `newuser:NAME`, `warn`, `usermenu`, `methods`).
- Every program has an offline simulator and an About naming C. André Ohlin, Umeå University.
- No scrolling: the window fits at 1536x864 (125 %) as in LibreUVVis: permanent right panel (measure buttons, sample,
  immediate settings, sample compartment), collapsible left panel (F9) or menus for the rest; lists/logs scroll in their box.
- Window text is plain, neutral lab language: no OPUS, recordings, protocol codes, nicknames (Harry), test dates or
  dev notes (only the traffic log is technical).
