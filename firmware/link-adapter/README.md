# LibreIR link adapter (Raspberry Pi Pico / Pico 2)

Replaces the PC's old link interface card for Sally: USB on one side, the bench's serial link (two wires, each byte
acknowledged, transputer style) and three control lines on the other. LibreIR finds it as a USB serial port.
**Untested on the real bench.** The adapter finds the link speed and which cable pin does what by itself.

## Wiring

Every signal pin of the bench's cable (1, 2, 5, 8, 9; 3, 4, 6, 7 are ground) has both an input and a switchable output,
so the adapter can give any pin any role:

| Per cable pin (k = 0..4 for pins 1, 2, 5, 8, 9) | Pico pin |
|---|---|
| input: cable pin -> 74LVC245 (3.3 V) A(k+1) -> B(k+1) -> | GP21, GP22, GP26, GP27, GP28 |
| output: GP2..GP6 -> 74AHCT125 gate (5 V) -> 330 ohm -> cable pin | GP2..GP6 |
| that gate's enable (/OE, 10 k pull-up to 3.3 V: off until chosen) | GP16..GP20 |

At connect LibreIR asks the adapter to probe (`P`): it tries 10 and 20 Mbit/s, both data directions, three reset
pins and both reset polarities, each with a reset and one memory read, and keeps what answers. The roles can also be
set (`C`) and read (`Q`). The 74LVC245 runs from 3V3 (DIR to 3V3, /OE to GND, unused A inputs to GND); the two
74AHCT125 run from VBUS (5 V; unused /OE to 5 V, unused A to GND).

## Build

```
cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2   # or pico
cmake --build build          # build/libreir_link.uf2
```


Flash: hold BOOTSEL while plugging in, copy the `.uf2` to the RPI-RP2 (RP2350) drive.

## Self-test

A wire between cable pins 1 and 2 (the default roles: data out on 1, in on 2), then `python3 loopback.py /dev/ttyACM0` (pyserial; on Windows `COM5`): the adapter
acknowledges its own bytes, so what it writes comes back.

## Frames

See `src/core/sallylink.h`. Bytes from the bench are acknowledged as they arrive and kept (32 KiB) until LibreIR
reads them; a write waits for each byte's acknowledge (200 ms, then status 1).
