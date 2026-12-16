#!/usr/bin/env python3
"""Link adapter self-test (version 2). Needs pyserial.

  python3 loopback.py PORT            internal loopback: the adapter's receiver listens to its own output pin
                                      (no wire, nothing connected needed)
  python3 loopback.py PORT --wire     with cable pins 1 and 2 joined (BUILD.md, step 4)

The adapter sends random bytes, acknowledges them itself as they come back, and the test checks that every byte
returns in order and that every write was acknowledged. Never with the bench connected. A smoke test: the adapter
acknowledges its own bytes only after they end, so overlapped acknowledgements and back-to-back bytes from a peer
need a second Pico (DESIGN.md, test plan step 1).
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
    cmd(port, "L", b"\x02" if "--wire" in a else b"\x01")   # (2: the cable's pin 2, joined to pin 1)
    try:
        ok = run(port)
    finally:
        cmd(port, "L", b"\x00")     # back to the cable's pin 2
    print("LOOPBACK", "PASSED" if ok else "FAILED")
    sys.exit(0 if ok else 1)


def run(port):
    cmd(port, "X")
    ok = True
    for size in (1, 2, 100, 4096, 16384):
        data = os.urandom(size)
        t = time.time()
        for k in range(0, size, 4096):   # at most 4096 bytes per write
            cmd(port, "W", data[k:k + 4096])
        back = cmd(port, "R", struct.pack("<IH", size, 1000), size)
        dt = time.time() - t
        same = back == data
        ok &= same
        print(f"{size:6} bytes: {'ok' if same else 'DIFFERENT'}  ({size / dt / 1000:.0f} kB/s)")
    left = struct.unpack("<I", cmd(port, "A", reply=4))[0]
    broken, lost, stray, late = struct.unpack("<IIII", cmd(port, "E", reply=16))
    print(f"left over {left}, broken {broken}, lost {lost}, stray acknowledgements {stray}, late {late}")
    for pin in (8, 9):
        mv = struct.unpack("<H", cmd(port, "G", bytes([pin]), 2))[0]
        print(f"cable pin {pin}: {mv / 1000:.2f} V")
    return ok and left == 0 and broken == 0 and lost == 0 and stray == 0 and late == 0


if __name__ == "__main__":
    main()
