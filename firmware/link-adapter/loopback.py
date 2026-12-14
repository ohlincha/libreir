#!/usr/bin/env python3
"""Link adapter self-test (version 2). Needs pyserial.

  python3 loopback.py PORT            internal loopback: the adapter's receiver listens to its own output pin
                                      (no wire, nothing connected needed)
  python3 loopback.py PORT --wire     with a wire from cable pin 1 to pin 2 (BUILD.md, step 4)

The adapter sends random bytes, acknowledges them itself as they come back, and the test checks that every byte
returns in order and that every write was acknowledged. Never with the bench connected.
"""
import os
import struct
import sys
import time

import serial


def cmd(port, c, payload=b"", reply=0):
    port.write(bytes([ord(c)]) + struct.pack("<H", len(payload)) + payload)
    if c == "V":
        head = port.read(2)
        return port.read(head[1]) if len(head) == 2 else b""
    head = port.read(2)
    if len(head) != 2 or head[0] != ord(c) | 0x20:
        sys.exit(f"no answer to {c!r}: {head!r}")
    if head[1] != 0:
        sys.exit(f"{c!r}: status {head[1]} ({'timed out' if head[1] == 1 else 'error'})")
    return port.read(reply) if reply else b""


def main():
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    port = serial.Serial(a[0], 115200, timeout=5)
    print(cmd(port, "V").decode())
    cmd(port, "L", b"\x00" if "--wire" in a else b"\x01")
    cmd(port, "X")
    ok = True
    for size in (1, 2, 100, 4000, 16384):
        data = os.urandom(size)
        t = time.time()
        cmd(port, "W", data)
        back = cmd(port, "R", struct.pack("<IH", size, 1000), size)
        dt = time.time() - t
        same = back == data
        ok &= same
        print(f"{size:6} bytes: {'ok' if same else 'DIFFERENT'}  ({size / dt / 1000:.0f} kB/s)")
    left = struct.unpack("<I", cmd(port, "A", reply=4))[0]
    broken, lost, stray = struct.unpack("<III", cmd(port, "E", reply=12))
    print(f"left over {left}, broken {broken}, lost {lost}, stray acknowledgements {stray}")
    for pin in (8, 9):
        mv = struct.unpack("<H", cmd(port, "G", bytes([pin]), 2))[0]
        print(f"cable pin {pin}: {mv / 1000:.2f} V")
    cmd(port, "L", b"\x00")
    ok &= left == 0 and broken == 0 and lost == 0 and stray == 0
    print("LOOPBACK", "PASSED" if ok else "FAILED")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
