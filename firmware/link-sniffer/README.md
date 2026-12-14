# Link sniffer (Raspberry Pi Pico / Pico 2)

Listens to both wires of a serial link of the transputer kind (two wires, each byte acknowledged, 10 or 20 Mbit/s)
and streams every byte and acknowledgement, with its time in microseconds, to a computer over USB. Unlike a sampling
logic analyser it has no window: it records as long as you like. **Listen only:** it never drives a pin (except in
the self-test, below).

## Wiring

Each wire through a 74LVC245 at 3.3 V (5 V tolerant inputs) to the Pico: wire A on **GP2**, wire B on **GP3**. On the
logic-analyser board these are CH1 and CH2, so the board needs no change: flash this firmware instead of the
analyser's, and flash the analyser's back afterwards.

## Use

```
python3 linksniff.py record /dev/ttyACM0 run.lsn         # until Ctrl-C; commands and stream runs shown as they come
python3 linksniff.py decode run.lsn                      # run-decoded/dialogue.txt + one CSV per stream run
```

pyserial is needed for `record` and `selftest`. On Windows the port is e.g. `COM5`.

## Self-test (bare Pico only)

```
python3 linksniff.py selftest /dev/ttyACM0 --seconds 30
```

The Pico sends test traffic on GP2 and GP3 itself and reads it back, with no gaps between packets (the tightest
timing a link allows): a counter value every 50 µs on B (each byte acknowledged on A), and every 2000 values an end
byte, a command and its reply (in bursts of eight back-to-back bytes). The test checks that the counter runs on
without a gap through the whole recording, that every scan's messages arrive, that bytes and acknowledgements match
and that nothing was lost; it exits with status 1 if not. **Only on a bare Pico:** on the analyser board the 74LVC245
drives the same pins. Passed on a Pico 2 H (0.3): 10 s, 199 825 values in 99 scans, no losses, no broken bytes; also after a capture left running by a killed recorder.

With nothing connected the inputs float and the recording shows occasional "broken byte" lines: that is noise, not
traffic.

## Build

```
cmake -S . -B build -G Ninja -DPICO_SDK_PATH=/path/to/pico-sdk -DPICO_BOARD=pico2   # or pico
cmake --build build          # build/link_sniffer.uf2
```

Flash: hold BOOTSEL while plugging in, copy the `.uf2` to the drive. Opening the serial port at 1200 baud also
restarts the Pico into flash mode.

## How it works

Two PIO state machines (one per wire) at 8 cycles per bit: a rise counts only if the line is still high a quarter
and half a bit later (ringing spikes are ignored), the second bit tells a data byte from an acknowledgement, the data
bits are sampled in their middles and the stop bit is checked twice (a high stop bit marks a broken byte). Both
keep up with back-to-back packets. The second core time-stamps each packet into a 192 KiB ring and notes FIFO or
ring overflows; the first sends whole records only as fast as USB takes them, in 6-byte records (time 4, type 1,
value 1; see `main.c`), a time mark from the second core after each quiet second (so times only go forward and stay right past the 71-minute wrap) and an end
record on stop. The system clock runs at 160 MHz, a mild overclock (the chips are rated 133 and 150 MHz).
