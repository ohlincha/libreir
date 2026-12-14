#!/usr/bin/env python3
"""Record and decode a serial link of the transputer kind with the link-sniffer firmware.

  python3 linksniff.py record PORT FILE.lsn [--seconds N] [--20]   record until Ctrl-C (or N s); prints as it goes
  python3 linksniff.py decode FILE.lsn [OUTDIR]                    dialogue + streams, one CSV per stream run
  python3 linksniff.py selftest PORT [--seconds N]                 BARE PICO ONLY (not on the analyser board):
        the Pico sends test traffic on its own two input pins and reads it back; checks every value and message

Wire A is GP2 (on the logic-analyser board: CH1), wire B is GP3 (CH2). Needs pyserial for record only.

The .lsn file: the header line "LSNF1\\n", then 6-byte records: time in microseconds (4, little endian, wraps), type
(bit 0 wire B, bit 1 acknowledge, bit 2 broken frame (stop bit high), bit 6 records lost before this one; 0x80 a time
mark, 0xFF the end: value 1 if records could not be sent), value.

Decoding (made for a bench that takes text commands and streams 16-bit values): on each wire, bytes closer than
STREAM_GAP_US to each other form a burst. A burst of exactly two bytes is one little-endian signed 16-bit value; other
bytes are shown as text (when the message has a carriage return) or hex. A stream run ends where either wire sends
other bytes, at a loss, or after a gap of more than RUN_GAP_US; a text message ends when the other wire speaks or after TEXT_GAP_US.
"""
import os
import struct
import sys
import time

REC = 6
STREAM_GAP_US = 4        # the two bytes of a value: 1.1 us apart on the wire, 0-2 us in the timestamps (self-test: 592 607 pairs)
RUN_GAP_US = 5000
TEXT_GAP_US = 50000     # one message: a slow command's reply comes a character every ~6 ms


class Clock:
    """Extends the 32-bit microsecond times across wraps (the firmware sends a time mark at least every second)."""

    def __init__(self):
        self.hi = 0
        self.last = None

    def __call__(self, t):
        if self.last is not None and self.last - t > 1 << 31:   # gone back by more than half the range: a wrap
            self.hi += 1 << 32
        self.last = t
        return t + self.hi


def parse(data, clock):
    """6-byte records -> (time, type, value); stops at the end record, whose value is returned as ('end', value)"""
    for i in range(0, len(data) - REC + 1, REC):
        t, typ, val = struct.unpack_from("<IBB", data, i)
        if typ == 0xFF:
            yield None, "end", val
            return
        yield clock(t), typ, val


def records(data):
    if not data.startswith(b"LSNF1\n"):
        raise SystemExit("not a link-sniffer file")
    yield from parse(data[6:], Clock())


def show(b):
    return chr(b) if 32 <= b < 127 else ("|" if b == 13 else "<%02x>" % b)


class Decoder:
    """Turns records into lines of text and stream runs."""

    def __init__(self, out=print, keep=True):
        self.out = out
        self.keep = keep                 # keep finished stream runs (decode); not while recording for hours
        self.t0 = None
        self.text = {0: [], 1: []}       # pending text bytes per wire: (t, value)
        self.burst = {0: [], 1: []}      # bytes closer than STREAM_GAP_US: (t, value)
        self.run = {0: [], 1: []}        # stream values: (t, value)
        self.runs = []                   # finished runs: (wire, [(t, value)])
        self.counts = [0, 0, 0, 0, 0, 0] # bytes A, bytes B, acks A, acks B, losses, broken frames
        self.end = None                  # value of the end record, None if there was none

    def rel(self, t):
        return (t - self.t0) / 1e6

    def flush_text(self, w):
        if self.text[w]:
            t = self.text[w][0][0]
            vals = [v for _, v in self.text[w]]
            if 13 in vals:   # a text message
                s = "".join(show(v) for v in vals)
            else:            # control bytes
                s = " ".join("%02x" % v for v in vals)
            self.out("%12.6f %s %s" % (self.rel(t), "AB"[w], s))
            self.text[w] = []

    def end_run(self, w):
        r = self.run[w]
        if r:
            vals = [v for _, v in r]
            k = max(range(len(vals)), key=lambda i: abs(vals[i]))
            dt = (r[-1][0] - r[0][0]) / max(1, len(r) - 1)
            self.out("%12.6f %s stream: %d values, every %.1f us, %d..%d, largest |%d| at value %d"
                     % (self.rel(r[0][0]), "AB"[w], len(vals), dt, min(vals), max(vals), abs(vals[k]), k))
            if self.keep:
                self.runs.append((w, r))
            self.run[w] = []

    def flush_texts(self, before=None):
        """print the pending text of both wires, oldest first (only text that started before `before`)"""
        for w in sorted((0, 1), key=lambda w: self.text[w][0][0] if self.text[w] else 0):
            if self.text[w] and (before is None or self.text[w][0][0] < before):
                self.flush_text(w)

    def close_burst(self, w):
        b = self.burst[w]
        if not b:
            return
        self.burst[w] = []
        if len(b) == 2:                  # one value
            val = b[0][1] | b[1][1] << 8
            if val >= 32768:
                val -= 65536
            self.flush_texts(b[0][0])
            if self.run[w] and b[0][0] - self.run[w][-1][0] > RUN_GAP_US:
                self.end_run(w)
            self.run[w].append((b[0][0], val))
            return
        # text or control bytes: they end the streams on both wires that came before them
        for o in (0, 1):
            if self.run[o] and self.run[o][-1][0] <= b[0][0]:
                self.end_run(o)
        o = 1 - w
        if self.text[w] and self.text[o] and self.text[o][-1][0] > self.text[w][-1][0]:
            self.flush_texts()           # the other wire spoke since: a new turn of the dialogue
        if self.text[w] and b[0][0] - self.text[w][-1][0] > TEXT_GAP_US:
            self.flush_text(w)
        self.text[w].extend(b)

    def close_bursts(self, now=None):
        """close the bursts that are complete (all when now is None), oldest first"""
        ready = [w for w in (0, 1) if self.burst[w] and (now is None or now - self.burst[w][-1][0] > STREAM_GAP_US)]
        for w in sorted(ready, key=lambda w: self.burst[w][0][0]):
            self.close_burst(w)

    def break_all(self):
        self.close_bursts()
        items = [(self.run[w][0][0], 0, w) for w in (0, 1) if self.run[w]]
        items += [(self.text[w][0][0], 1, w) for w in (0, 1) if self.text[w]]
        for _, kind, w in sorted(items):
            (self.flush_text if kind else self.end_run)(w)

    def add(self, t, typ, v):
        if self.t0 is None:
            self.t0 = t
        w = typ & 1
        if typ & 0x40:
            self.counts[4] += 1
            self.break_all()
            self.out("%12.6f -- records lost here" % self.rel(t))
        if typ & 0x80:                   # time mark
            return
        if typ & 2:
            self.counts[2 + w] += 1
            return
        self.counts[w] += 1
        if typ & 4:
            self.counts[5] += 1
            self.break_all()
            self.out("%12.6f %s broken byte (%02x)" % (self.rel(t), "AB"[w], v))
            return
        b = self.burst[w]
        if b and t - b[-1][0] > STREAM_GAP_US:
            self.close_burst(w)
        self.burst[w].append((t, v))

    def tick(self, now):
        """called before each record (and at the end): settle what is complete"""
        self.close_bursts(now)
        items = []
        for w in (0, 1):
            if self.text[w] and now - self.text[w][-1][0] > TEXT_GAP_US:
                items.append((self.text[w][0][0], 1, w))
            r = self.run[w]
            # a run ends after a quiet RUN_GAP_US, unless a burst still open on its wire may continue it
            if r and now - r[-1][0] > RUN_GAP_US and not (self.burst[w] and self.burst[w][0][0] - r[-1][0] <= RUN_GAP_US):
                items.append((r[0][0], 0, w))
        for _, kind, w in sorted(items):
            (self.flush_text if kind else self.end_run)(w)

    def feed(self, t, typ, v):
        if typ == "end":
            self.end = v
            return
        self.tick(t)
        self.add(t, typ, v)

    def finish(self):
        self.break_all()
        a, b, aa, ab, lost, broken = self.counts
        self.out("bytes A %d, B %d; acknowledgements A %d, B %d; losses %d; broken bytes %d"
                 % (a, b, aa, ab, lost, broken))
        if self.end is None:
            self.out("-- the recording has no end mark: it may be cut short")
        elif self.end:
            self.out("-- records were lost at the end")


def record(port, path, seconds=None, fast=False, test=False):
    import serial
    import signal
    stop = []
    signal.signal(signal.SIGINT, lambda *_: stop.append(1))   # finish the current read, then stop cleanly
    s = serial.Serial(port, timeout=0.05)
    s.write(b"x")                    # stop a capture left running; it may take a few seconds to drain
    quiet = time.time() + 0.3
    give_up = time.time() + 6
    while time.time() < quiet and time.time() < give_up:
        if s.read(65536):
            quiet = time.time() + 0.3
    s.reset_input_buffer()
    s.write(b"B" if fast else b"b")  # only taken while the self-test is off
    if test:
        s.write(b"t")
        time.sleep(0.2)
        ans = s.read(200)
        if b"test off" in ans:      # it was on already: turn it on again
            s.write(b"t")
            time.sleep(0.2)
            ans = s.read(200)
        print(ans.decode(errors="replace").strip())
    s.write(b"v")
    time.sleep(0.2)
    print(s.read(200).decode(errors="replace").strip() or "(no answer to 'v')")
    s.write(b"s")
    head = s.read_until(b"LSNF1\n", 64)
    if not head.endswith(b"LSNF1\n"):
        raise SystemExit("the sniffer did not start (got %r)" % head)
    dec = Decoder(keep=False)
    clock = Clock()
    buf = b""
    end = time.time() + seconds if seconds else None
    stopping = None
    with open(path, "wb") as f:
        f.write(b"LSNF1\n")
        while dec.end is None:
            if stopping is None and (stop or (end is not None and time.time() >= end)):
                s.write(b"x")
                stopping = time.time() + 5
            if stopping is not None and time.time() > stopping:
                break
            d = s.read(65536)
            if not d:
                continue
            buf += d
            n = len(buf) - len(buf) % REC
            for t, typ, v in parse(buf[:n], clock):
                dec.feed(t, typ, v)
            if dec.end is not None:          # keep the file up to the end record only
                k = buf.index(bytes([0xFF]), 4)
                while (k - 4) % REC:
                    k = buf.index(bytes([0xFF]), k + 1)
                n = k + 2
            f.write(buf[:n])
            buf = buf[n:]
        if test:
            s.write(b"t")
    dec.finish()
    print("saved", path)
    return dec


def decode(path, outdir=None):
    data = open(path, "rb").read()
    outdir = outdir or os.path.splitext(path)[0] + "-decoded"
    os.makedirs(outdir, exist_ok=True)
    lines = []
    dec = Decoder(lines.append)
    for rec in records(data):
        dec.feed(*rec)
    dec.finish()
    with open(os.path.join(outdir, "dialogue.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    for i, (w, r) in enumerate(dec.runs, 1):
        with open(os.path.join(outdir, "stream-%03d-%s.csv" % (i, "AB"[w])), "w") as f:
            f.write("index,time_s,value\n")
            for k, (t, v) in enumerate(r):
                f.write("%d,%.6f,%d\n" % (k, dec.rel(t), v))
    print("\n".join(lines[-40:]))
    print("written:", outdir, "(dialogue.txt, %d stream files)" % len(dec.runs))


def selftest(port, seconds=10):
    path = "selftest.lsn"
    record(port, path, seconds, test=True)
    texts = []
    dec = Decoder(texts.append)
    for rec in records(open(path, "rb").read()):
        dec.feed(*rec)
    dec.finish()
    bad = []
    vals = [v & 0xFFFF for w, r in dec.runs for _, v in r]
    if any(w != 1 for w, _ in dec.runs):
        bad.append("a stream on wire A")
    for a, b in zip(vals, vals[1:]):     # one counter across all runs: nothing may be missing between scans
        if b != (a + 1) & 0xFFFF:
            bad.append("value %d followed by %d" % (a, b))
            break
    want = {"A": {"A <e0><c8>TST|", "A a8"}, "B": {"B 00", "B STA|00|ANS|TST0|"}}   # two turns each per scan
    lines = [" ".join(x.split()[1:]) for x in texts if x[:1] == " "]
    msgs = [x for x in lines if "stream" not in x]
    odd = [x for x in msgs if x[:2] not in ("A ", "B ")]      # losses, broken bytes
    for wire in "AB":
        m = [x for x in msgs if x.startswith(wire + " ")]
        inner = m[1:-1]                  # the first and last may be cut by the start and stop
        odd += [x for x in inner if x not in want[wire]]
        scans = len(vals) // 2000
        if len(inner) < 2 * scans - 4:
            bad.append("%d %s messages for %d scans" % (len(inner), wire, scans))
    scans = len(vals) // 2000
    a, b, aa, ab, lost, broken = dec.counts
    if abs(b - aa) > 8 or abs(a - ab) > 8:   # the start and stop may cut a burst of eight
        bad.append("bytes and acknowledgements do not match: B %d / acks A %d, A %d / acks B %d" % (b, aa, a, ab))
    if dec.end != 0:
        bad.append("no clean end mark (%r)" % dec.end)
    print("values %d (%.0f a second), runs %d, scans %d, losses %d, broken bytes %d"
          % (len(vals), len(vals) / seconds, len(dec.runs), scans, lost, broken))
    print("messages seen:", sorted(set(msgs)))
    ok = not bad and not lost and not broken and len(vals) > 0.9 * seconds * 20000 * 2000 / 2011 and not odd
    for x in bad[:5] + odd[:5]:
        print("  problem:", x)
    print("SELF-TEST", "PASSED" if ok else "FAILED")
    return ok


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == "record":
        secs = float(a[a.index("--seconds") + 1]) if "--seconds" in a else None
        record(a[1], a[2], secs, "--20" in a)
    elif len(a) >= 2 and a[0] == "selftest":
        sys.exit(0 if selftest(a[1], float(a[a.index("--seconds") + 1]) if "--seconds" in a else 10) else 1)
    elif len(a) >= 2 and a[0] == "decode":
        decode(a[1], a[2] if len(a) > 2 else None)
    else:
        print(__doc__)
