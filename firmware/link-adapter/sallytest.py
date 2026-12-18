#!/usr/bin/env python3
"""First contact with Sally through the link adapter (DESIGN.md, test plan steps 3-6). Needs pyserial.

  python3 sallytest.py PORT            the adapter, listen, then VSN and TST only (the bench already greeted)
  python3 sallytest.py PORT --first    the first run after the adapter meets the bench (power-up): also steps 3-5,
                                       the start-up exchange, which the vendor software sends once per start
  python3 sallytest.py PORT --step 3   stop after step 3
  python3 sallytest.py PORT --desk     on the desk, no bench: internal loopback (steps 1-3 only mean anything)
  python3 sallytest.py PORT --release  the bench is stuck: send one acknowledgement (firmware 0.6.2+), log what
                                       arrives in the next 2 s, and stop. Only by hand, with André's OK.

Only what the vendor software was seen to send at its start, plus the read-only VSN and TST:
  1  the adapter, and the voltages of cable pins 8 (bench on: ~4.6 V) and 9
  2  listen: nothing should arrive by itself
  3  one byte (B3): the bench must acknowledge it                 (--first only)
  4  the start-up exchange: 88 -> "1", D8 -> D8, E0, B0 -> "TC VSN 1.86"  (--first only)
  5  the first command: CHK501=0 -> "CHK490,..."              (--first only)
  6  VSN -> "VSNI 66V/1.86", TST -> "TST0"
Stops at the first status 14: no retry (see the Sally checklist). Never sends 98, 80, 90, MIN, END or RST.
Every byte both ways goes to sallytest-<date>-<time>.log next to this script.
"""
import os
import struct
import sys
import time

import serial

LOG = None


def log(text):
    line = f"{time.time():.6f} {text}"
    print(line)
    LOG.write(line + "\n")
    LOG.flush()


READ_MAX = 16384   # the adapter's largest 'R' (main.c)


def frame(port, c, payload=b"", reply=0):
    port.write(c.encode() + struct.pack("<H", len(payload)) + payload)
    head = port.read(2)
    if len(head) != 2 or head[0] != ord(c.lower()):
        raise RuntimeError(f"adapter: no answer to {c!r} (got {head!r})")
    if c == "V":
        return port.read(head[1])
    if head[1] != 0:
        if c in "WR" and head[1] == 1:
            return None   # not acknowledged / not enough bytes (they stay waiting)
        raise RuntimeError(f"adapter: {c!r} status {head[1]}")   # 2: an error (e.g. a read over READ_MAX)
    return port.read(reply) if reply else b""


def send(port, data):
    ok = frame(port, "W", data) is not None
    log(f"PC    {data.hex(' ')}  {'acknowledged' if ok else 'NOT ACKNOWLEDGED'}")
    return ok


def receive(port, n, timeout_ms):
    got = frame(port, "R", struct.pack("<IH", n, timeout_ms), n)
    return got


def waiting(port):
    return struct.unpack("<I", frame(port, "A", reply=4))[0]


def drain(port, quiet_ms=150, limit_s=30.0, until=None):
    """Everything the bench sends until it has been quiet for quiet_ms (or, with until, has sent that ending).
    The bench can pause over 100 ms inside one reply (Sally 12-15: '1' then '\\r' later)."""
    out = b""
    t_end = time.time() + limit_s
    last = time.time()
    while time.time() < t_end:
        n = min(waiting(port), READ_MAX)   # the adapter refuses reads over READ_MAX (status 2)
        if n:
            got = receive(port, n, 100)
            if got is None:   # fewer bytes than it said were waiting: note it, they stay queued
                log(f"read of {n} bytes timed out; waiting now {waiting(port)}")
            out += got or b""
            last = time.time()
            if until is not None and out.endswith(until):
                break
        elif (time.time() - last) * 1000 > quiet_ms:
            break
        else:
            time.sleep(0.005)
    if out:
        log(f"bench {out.hex(' ')}  {show(out)}")
    return out


def show(b):
    return "".join(chr(c) if 32 <= c < 127 else ("|" if c == 13 else f"<{c:02x}>") for c in b)


def command(port, text, wait_s=60.0):
    """C8 text 0D; the bench's 00 when done; A8; then STA 0D status 0D [ANS 0D reply 0D]."""
    if not send(port, b"\xc8" + text.encode() + b"\r"):
        return None
    done = receive(port, 1, int(wait_s * 1000))
    if done != b"\x00":
        log(f"bench {(done or b'').hex(' ')}  expected 00 (command done); got {'nothing' if not done else 'other'}")
        return None
    log("bench 00  (done)")
    if not send(port, b"\xa8"):
        return None
    reply = drain(port, quiet_ms=500, limit_s=10)
    parts = reply.split(b"\r")
    if len(parts) < 2 or parts[0] != b"STA":
        log(f"unexpected reply to {text}")
        return None
    status = parts[1].decode(errors="replace")
    answer = parts[3].decode(errors="replace") if len(parts) > 3 and parts[2] == b"ANS" else ""
    log(f"{text}: status {status}" + (f", answer {answer}" if answer else ""))
    if status == "14":
        stop(f"status 14 after {text}. Send nothing more; follow the Sally checklist (photograph, MST in the vendor "
             "software's command window, power cycle).")
    return status, answer


def errors(port):
    b, lost, stray, late = struct.unpack("<IIII", frame(port, "E", reply=16))
    log(f"adapter counts: broken {b}, lost {lost}, stray acknowledgements {stray}, late {late}")
    return b, lost, stray, late


def stop(why):
    log("STOP: " + why)
    sys.exit(1)


def startup(port, last):
    """Steps 4-5: the start-up exchange (once per power-up, as the vendor software does once per start)."""
    log("step 4: the start-up exchange")
    time.sleep(0.3)
    send(port, b"\x88")
    if drain(port, 500, 3, until=b"1\r") != b"1\r":
        stop("expected '1' after 88")
    time.sleep(0.2)
    send(port, b"\xd8")
    if drain(port, 500, 3, until=b"\xd8") != b"\xd8":
        stop("expected D8 after D8")
    time.sleep(0.1)
    send(port, b"\xe0")
    time.sleep(0.1)
    send(port, b"\xb0")
    v = drain(port, 500, 3, until=b"\r\r")
    if not v.startswith(b"TC VSN"):
        stop("expected 'TC VSN ...' after B0")
    if last < 5:
        return False

    log("step 5: the first command, CHK501=0")
    r = command(port, "CHK501=0")
    if not r or r[0] != "00":
        stop("CHK501=0 not answered as expected")
    if last < 6:
        return False
    return True


def main():
    global LOG
    a = sys.argv[1:]
    if not a:
        sys.exit(__doc__)
    last = int(a[a.index("--step") + 1]) if "--step" in a else 6
    name = os.path.join(os.path.dirname(os.path.abspath(__file__)), time.strftime("sallytest-%Y%m%d-%H%M%S.log"))
    LOG = open(name, "w")
    port = serial.Serial(a[0], 115200, timeout=70)
    port.reset_input_buffer()

    log("step 1: the adapter")
    log(frame(port, "V").decode())
    frame(port, "L", b"\x01" if "--desk" in a else b"\x00")
    for pin in (8, 9):
        mv = struct.unpack("<H", frame(port, "G", bytes([pin]), 2))[0]
        log(f"cable pin {pin}: {mv / 1000:.2f} V")
    if "--release" in a:
        log("release: one acknowledgement")
        frame(port, "X")
        port.write(b"K\0\0")
        k = port.read(2)
        log("release sent" if k == b"k\0" else f"release: adapter answered {k.hex(' ')} (1: merged with a due one)")
        time.sleep(2)
        extra = drain(port, 50, 1)
        errors(port)
        log("bytes after the release: " + (show(extra) if extra else "none"))
        return
    if last < 2:
        return

    log("step 2: listen for 2 s")
    frame(port, "X")
    time.sleep(2)
    extra = drain(port, 50, 1)
    errors(port)
    if extra:
        log("bytes arrived without being asked for (see above)")
    if last < 3:
        return
    first = "--first" in a
    if not first:
        log("steps 3-5 skipped: the start-up exchange is sent once per power-up (--first)")

    if first:
        log("step 3: one byte, B3")
        if not send(port, b"\xb3"):
            stop("the bench did not acknowledge B3. See DESIGN.md step 4: first pin 9 high (BUILD.md 6a), then stage 2.")
        errors(port)
        if last < 4 or not startup(port, last):
            return
    if last < 6:
        return

    log("step 6: VSN and TST")
    r = command(port, "VSN")
    if not r or not r[1].startswith("VSNI"):
        stop("VSN not answered as expected")
    for _ in range(20):
        r = command(port, "TST")
        if not r:
            stop("TST not answered")
        if r[1] == "TST0":
            break
        time.sleep(0.4)
    else:
        stop(f"TST never read TST0 (last {r[1]}): send no motor command")
    errors(port)
    log("ALL STEPS PASSED: the adapter talks to the bench. Log: " + name)


if __name__ == "__main__":
    main()
