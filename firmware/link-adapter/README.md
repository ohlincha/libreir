# LibreIR link adapter (Raspberry Pi Pico 2)

Replaces Sally's PC interface card: USB on one side, the bench's 9-pin link cable on the other. LibreIR speaks the
bench's own dialogue through it. **Version 2, firmware 0.4: not yet run on a Pico or on the bench.**

- `DESIGN.md`: what the cable carries, the circuit, the parts, the firmware, LibreIR's side, the test plan.
- `BUILD.md`: stage 1 on the line-probe board (one resistor and three wires).
- `main.c`, `link.pio`: the firmware (Pico 2 only). `loopback.py`: the self-test.

## Build

```
cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2
cmake --build build          # build/libreir_link.uf2
```

Flash: hold BOOTSEL while plugging in, copy the `.uf2` to the RP2350 drive.

Version 1 (firmware 0.2, any Pico, the PC card's board protocol over the cable) is in the git history: the
recordings of 2026-12-14 showed that the cable carries the bench's text dialogue instead.
