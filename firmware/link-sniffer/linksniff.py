#!/usr/bin/env python3
"""Record and decode a serial link of the transputer kind with the link-sniffer firmware.

  python3 linksniff.py record PORT FILE.lsn [--seconds N] [--20]   record until Ctrl-C (or N s); prints as it goes
  python3 linksniff.py decode FILE.lsn [OUTDIR]                    dialogue + streams, one CSV per stream run
  python3 linksniff.py selftest PORT [--seconds N]                 BARE PICO ONLY (not on the analyser board):
        the Pico sends test traffic on its own two input pins and reads it back; checks every value and message

Wire A is GP2 (on the logic-analyser board: CH1), wire B is GP3 (CH2). Needs pyserial for record only.

The .lsn file: the header line "LSNF1\\n", then 6-byte records: time in microseconds (4, little endian, wraps), type
(bit 0 wire B, bit 1 acknowledge, bit 6 records lost before this one, 0xFF end), value.

Decoding (made for a bench that takes text commands and streams 16-bit values): on each wire, bytes closer than
STREAM_GAP_US to each other form a pair = one little-endian signed 16-bit value; other bytes are shown as text (printable)
or hex. A stream run ends where the other wire sends a single byte, or after a gap of more than RUN_GAP_US.
"""
import os
import struct
import sys
import time

REC = 6
STREAM_GAP_US = 4        # the two bytes of a value: 1.1 us apart on the wire, 0-2 us in the timestamps (self-test: 592 607 pairs)
RUN_GAP_US = 5000


def records(data):
    if not data.startswith(b"LSNF1\n"):
        raise SystemExit("not a link-sniffer file")
    data = data[6:]
    hi = 0
    last = None
    for i in range(0, len(data) - REC + 1, REC):
        t, typ, val = struct.unpack_from("<IBB", data, i)
        if typ == 0xFF:
            break
        if last is not None and t < last:
            hi += 1 << 32           # the 32-bit microsecond counter wrapped
        last = t
        yield t + hi, typ & 1, bool(typ & 2), bool(typ & 0x40), val


def show(b):
    return chr(b) if 32 <= b < 127 else ("|" if b == 13 else "<%02x>" % b)


class Decoder:
    """Turns records into lines of text and stream runs."""

    def __init__(self, out=print, keep=True):
        self.out = out
        self.keep = keep                 # keep finished stream runs (decode); not while recording for hours
        self.t0 = None
        self.text = {0: [], 1: []}       # pending single bytes per wire: (t, value)
        self.pend = {0: None, 1: None}   # first byte of a possible pair
        self.run = {0: [], 1: []}        # stream values: (t, value)
        self.runs = []                   # finished runs: (wire, [(t, value)])
        self.counts = [0, 0, 0, 0, 0]    # bytes A, bytes B, acks A, acks B, lost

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

    def single(self, w, t, v):
        """a byte that is not half of a value"""
        if self.run[w] and t - self.run[w][-1][0] > RUN_GAP_US:
            self.end_run(w)
        if self.text[w] and t - self.text[w][-1][0] > RUN_GAP_US:
            self.flush_text(w)
        self.text[w].append((t, v))

    def add(self, t, w, ack, lost, v):
        if self.t0 is None:
            self.t0 = t
        if lost:
            self.counts[4] += 1
            self.out("%12.6f -- records lost here (USB too slow)" % self.rel(t))
        if ack:
            self.counts[2 + w] += 1
            return
        self.counts[w] += 1
        p = self.pend[w]
        if p is not None and t - p[0] <= STREAM_GAP_US:
            val = p[1] | v << 8
            if val >= 32768:
                val -= 65536
            self.pend[w] = None
            if self.text[w]:
                self.flush_text(w)
            if self.run[w] and t - self.run[w][-1][0] > RUN_GAP_US:
                self.end_run(w)
            self.run[w].append((p[0], val))
            return
        if p is not None:
            self.single(w, *p)
        self.pend[w] = (t, v)
        # a byte on one wire ends the other wire's stream run (e.g. the PC's end-of-scan byte)
        o = 1 - w
        if self.run[o] and t - self.run[o][-1][0] > STREAM_GAP_US + 2:
            self.end_run(o)

    def tick(self, now):
        """called now and then: settle bytes that are clearly not half of a pair"""
        for w in (0, 1):
            p = self.pend[w]
            if p is not None and now - p[0] > STREAM_GAP_US:
                self.pend[w] = None
                self.single(w, *p)
            if self.text[w] and now - self.text[w][-1][0] > RUN_GAP_US:
                self.flush_text(w)

    def finish(self):
        self.tick(1 << 62)
        for w in (0, 1):
            self.flush_text(w)
            self.end_run(w)
        a, b, aa, ab, lost = self.counts
        self.out("bytes A %d, B %d; acknowledgements A %d, B %d; losses %d" % (a, b, aa, ab, lost))


def record(port, path, seconds=None, fast=False, test=False):
    import serial
    s = serial.Serial(port, timeout=0.05)
    s.write(b"x")
    time.sleep(0.2)
    s.reset_input_buffer()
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
    s.write(b"B" if fast else b"b")
    s.write(b"s")
    head = s.read_until(b"LSNF1\n", 64)
    if not head.endswith(b"LSNF1\n"):
        raise SystemExit("the sniffer did not start (got %r)" % head)
    dec = Decoder(keep=False)
    buf = b""
    end = time.time() + seconds if seconds else None
    with open(path, "wb") as f:
        f.write(b"LSNF1\n")
        try:
            while end is None or time.time() < end:
                d = s.read(65536)
                if not d:
                    if dec.t0 is not None and buf == b"":
                        pass
                    continue
                f.write(d)
                buf += d
                n = len(buf) - len(buf) % REC
                for t, w, ack, lost, v in records(b"LSNF1\n" + buf[:n]):
                    dec.add(t, w, ack, lost, v)
                    last = t
                buf = buf[n:]
                if n:
                    dec.tick(last)
        except KeyboardInterrupt:
            pass
        s.write(b"x")
        time.sleep(0.3)
        f.write(s.read(1 << 20))
        if test:
            s.write(b"t")
    dec.finish()
    print("saved", path)


def decode(path, outdir=None):
    data = open(path, "rb").read()
    outdir = outdir or os.path.splitext(path)[0] + "-decoded"
    os.makedirs(outdir, exist_ok=True)
    lines = []
    dec = Decoder(lines.append)
    for t, w, ack, lost, v in records(data):
        dec.tick(t)
        dec.add(t, w, ack, lost, v)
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
    dec = Decoder(lambda line: None)
    for t, w, ack, lost, v in records(open(path, "rb").read()):
        dec.tick(t)
        dec.add(t, w, ack, lost, v)
    dec.finish()
    bad = []
    nvals = 0
    for w, r in dec.runs:
        vals = [v & 0xFFFF for _, v in r]
        nvals += len(vals)
        if w != 1:
            bad.append("a stream on wire A")
        for a, b in zip(vals, vals[1:]):
            if b != (a + 1) & 0xFFFF:
                bad.append("value %d followed by %d" % (a, b))
                break
    texts = []
    dec2 = Decoder(texts.append)
    for t, w, ack, lost, v in records(open(path, "rb").read()):
        dec2.tick(t)
        dec2.add(t, w, ack, lost, v)
    dec2.finish()
    want = {"A <e0><c8>TST|<a8>", "B <00>STA|00|ANS|TST0|"}
    seen = set(" ".join(x.split()[1:]) for x in texts if "stream" not in x and "bytes" not in x)
    odd = sorted(x for x in seen if x not in want and not x.startswith("A <c8>") and "lost" not in x)
    a, b, aa, ab, lost = dec.counts
    print("values %d (%.0f a second), runs %d, losses %d" % (nvals, nvals / seconds, len(dec.runs), lost))
    print("messages seen:", sorted(seen))
    ok = not bad and not lost and nvals > 0.9 * seconds * 20000 and not odd
    for x in bad[:5] + odd[:5]:
        print("  problem:", x)
    print("SELF-TEST", "PASSED" if ok else "FAILED")


if __name__ == "__main__":
    a = sys.argv[1:]
    if len(a) >= 3 and a[0] == "record":
        secs = float(a[a.index("--seconds") + 1]) if "--seconds" in a else None
        record(a[1], a[2], secs, "--20" in a)
    elif len(a) >= 2 and a[0] == "selftest":
        selftest(a[1], float(a[a.index("--seconds") + 1]) if "--seconds" in a else 10)
    elif len(a) >= 2 and a[0] == "decode":
        decode(a[1], a[2] if len(a) > 2 else None)
    else:
        print(__doc__)
