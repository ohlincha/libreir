# Microscope stage (Lang MCL controller, serial)

Eos's motorised X/Y stage. Driver: `src/core/mclstage.h` (allowlist `mcl::checkCommand`, simulator), test
`tests/test_mcl.cpp`. Untested on the real stage: the start-up is as recorded against a stand-in controller; moves
follow the vendor software's code (not seen on the wire).

- Serial: 9600 baud, 8 data bits, no parity, 2 stop bits; the PC sends only while CTS is on; RTS and DTR off.
- Commands are ASCII ending in CR. `U` + one binary register byte (< 0x40) + decimal value = write; the same with the
  register byte + 0x40 = read back (answer: value + CR, compared with what was written). `U` + 0x40+reg alone = read.
- Registers: 0/1 target X/Y (steps), 3/4 position X/Y (`UC`, `UD`), 7 mode (`r` run to the targets, `j` joystick),
  8 ramp, 9 speed, 13/14 spindle pitch X/Y, 15 resolution (0.1 µm per unit; 10 = 1 µm per step).
- `j` + CR: status; the controller answers 6 bytes (meaning not known).
- Answers starting with `E` are error texts; one containing `AD` = an end switch was reached.
- Start-up: `j`, then ramp 10, speed 50, spindle X 10000, spindle Y 10000, resolution 10, each written and read back;
  then the positions are polled (every 0.5 s in the vendor software).
- Move: check the travel (X 0-74000, Y 0-49000 µm), µm to steps, write and check 0 and 1, then `U` 0x07 `r`.
- Joystick off (LibreIR): targets = the current position, then run, so the stage stays where the operator left it.
