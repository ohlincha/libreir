# LibreIR link adapter (Raspberry Pi Pico / Pico 2)

Replaces the PC's old link interface card for Sally: USB on one side, the bench's serial link (two wires, each byte
acknowledged, transputer style) and three control lines on the other. LibreIR finds it as a USB serial port.
**Untested on the real bench**: the link speed and which cable pin is which still come from a logic-analyser
recording; until then the defaults below are a first guess.

## Wiring (defaults)

| Pico pin | Signal | Direction |
|---|---|---|
| GP2 | link data out | to the bench (3.3 V drives its 5 V TTL input) |
| GP3 | link data in | from the bench, through a 74LVC245 powered from 3V3 |
| GP4 | reset | to the bench (active high) |
| GP5 | analyse / second control output | to the bench |
| GP6 | error | from the bench, through the 74LVC245 |
| GND | ground | cable ground pins |

Never wire a 5 V signal straight into a Pico pin: inputs go through the 74LVC245 (A side from the bench, B side to
the Pico, DIR to 3V3, OE to GND).

## Build

```
cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2   # or pico
cmake --build build          # build/libreir_link.uf2
```

Options with `-D`: `LINK_BITRATE=20000000` (default 10 Mbit/s), `PIN_LINK_OUT`, `PIN_LINK_IN`, `PIN_RESET`,
`PIN_ANALYSE`, `PIN_ERROR`, `RESET_ACTIVE_LOW=1`, `ERROR_ACTIVE_LOW=1`.

Flash: hold BOOTSEL while plugging in, copy the `.uf2` to the RPI-RP2 (RP2350) drive.

## Self-test

A wire from GP2 to GP3, then `python3 loopback.py /dev/ttyACM0` (pyserial; on Windows `COM5`): the adapter
acknowledges its own bytes, so what it writes comes back.

## Frames

See `src/core/sallylink.h`. Bytes from the bench are acknowledged as they arrive and kept (32 KiB) until LibreIR
reads them; a write waits for each byte's acknowledge (200 ms, then status 1).
