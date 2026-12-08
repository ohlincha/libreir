#!/usr/bin/env python3
"""Link adapter self-test: a wire from the link output pin to the link input pin (GP2 to GP3 by default).
The adapter then acknowledges its own bytes, so everything written comes back. Needs pyserial.
Usage: python3 loopback.py /dev/ttyACM0   (Windows: COM5)"""
import os, struct, sys, time
import serial

def cmd(port, c, payload=b"", reply=0):
    port.write(bytes([ord(c)]) + struct.pack("<H", len(payload)) + payload)
    head = port.read(2)
    if len(head) != 2 or head[0] != ord(c) | 0x20:
        sys.exit(f"no answer to {c!r}: {head!r}")
    if c == "V":
        return port.read(head[1])
    if head[1] != 0:
        sys.exit(f"{c!r}: status {head[1]} ({'timed out' if head[1] == 1 else 'error'})")
    return port.read(reply) if reply else b""

port = serial.Serial(sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0", 115200, timeout=3)
print(cmd(port, "V").decode())
cmd(port, "X")
for size in (1, 100, 4000, 16384):
    data = os.urandom(size)
    t = time.time()
    cmd(port, "W", data)
    back = cmd(port, "R", struct.pack("<IH", size, 1000), size)
    dt = time.time() - t
    print(f"{size:6} bytes: {'ok' if back == data else 'DIFFERENT'}  ({size / dt / 1000:.0f} kB/s)")
    if back != data:
        sys.exit(1)
print("line 0x10 (no error):", cmd(port, "G", b"\x10", 1)[0])
print("loopback ok")
