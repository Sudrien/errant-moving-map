#!/usr/bin/env python3
"""
tab5_send.py -- maps onto a Tab5's card over the USB-C cable, as the maps
page's "Send to the Tab5" does: feckless_console's "rb" and YMODEM.

    tab5_send.py /dev/ttyACM0 8/41/8-41-89_12-14_20261203.pmtiles ...
    tab5_send.py COM5 --from /media/stage us-mi_6_20261203.pmtiles

Each file goes to /sd/maps/<its path>, the path as given (relative to
--from, default here), so a piece keeps its 8/<x>/ folder. A file whose
SHA-256 on the card is already the same is skipped. plan_extracts.py
--send calls this for what it made.

It needs the map's own .bin running on the Tab5 (not the ELF in
Avoidant, which has no console; Avoidant's own console takes files too),
and pyserial: pip install pyserial.

The sender is web/index.html's ymodemSend() (Avoidant's web/ymodem.js),
in Python: YMODEM-G when the receiver asks for it ("rb -g"), else YMODEM
with CRC and 1 KiB blocks.

SPDX-License-Identifier: MIT
"""

import argparse
import hashlib
import os
import sys
import time

SOH, STX, EOT, ACK, NAK, CAN, SUB = 0x01, 0x02, 0x04, 0x06, 0x15, 0x18, 0x1A
C, G = 0x43, 0x47
BATCH = 64              # blocks a write while streaming, as the page's
DEST = "/sd/maps"


class YmodemError(Exception):
    pass


def crc16(data):
    crc = 0
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


try:                    # the table is some 20x faster for gigabytes
    import binascii
    if binascii.crc_hqx(b"123456789", 0) == 0x31C3:
        def crc16(data):  # noqa: F811
            return binascii.crc_hqx(data, 0)
except ImportError:
    pass


def block(seq, data, size):
    data = data[:size].ljust(size, bytes([SUB]))
    crc = crc16(data)
    return (bytes([STX if size == 1024 else SOH, seq & 0xFF, ~seq & 0xFF])
            + data + bytes([crc >> 8, crc & 0xFF]))


def header(name, size):
    t = ("%s\0%d\0" % (name, size)).encode()
    n = 128 if len(t) <= 128 else 1024
    if len(t) > n:
        raise YmodemError("file name too long: " + name)
    return block(0, t.ljust(n, b"\0"), n)     # a header is NUL-padded


class Link:
    """A serial port, read a byte or a line at a time."""

    def __init__(self, port):
        try:
            import serial
        except ImportError:
            raise SystemExit("sending to the Tab5 needs pyserial: pip install pyserial")
        self.s = serial.Serial(port, 115200, timeout=0.1)   # the rate is ignored
        self.buf = bytearray()

    def read(self, ms):
        end = time.monotonic() + ms / 1000
        while not self.buf:
            if time.monotonic() >= end:
                return -1
            self.buf += self.s.read(self.s.in_waiting or 1)
        return self.buf.pop(0)

    def peek(self):
        if not self.buf and self.s.in_waiting:
            self.buf += self.s.read(self.s.in_waiting)
        return self.buf[0] if self.buf else -1

    def write(self, b):
        self.s.write(b)

    def line(self, ms):
        end = time.monotonic() + ms / 1000
        while b"\n" not in self.buf:
            if time.monotonic() >= end:
                return None
            self.buf += self.s.read(self.s.in_waiting or 1)
        i = self.buf.index(b"\n")
        t = bytes(self.buf[:i]).decode("utf-8", "replace").rstrip("\r")
        del self.buf[:i + 1]
        return t

    def ask(self, cmd, done, ms):
        """cmd sent; the lines until one starting with any of done, or None."""
        self.buf.clear()
        self.s.reset_input_buffer()
        self.write((cmd + "\n").encode())
        lines, end = [], time.monotonic() + ms / 1000
        while True:
            t = self.line(max(0, (end - time.monotonic()) * 1000))
            if t is None:
                return None
            lines.append(t)
            if t.startswith(done):
                return lines


def wait_for(io, wanted, ms):
    end = time.monotonic() + ms / 1000
    while True:
        left = (end - time.monotonic()) * 1000
        if left <= 0:
            return -1
        c = io.read(left)
        if c < 0:
            return -1
        if c == CAN:
            if io.read(1000) == CAN:
                raise YmodemError("cancelled by the Tab5")
            continue
        if c in wanted:
            return c


def acked(io, b):
    for _ in range(10):
        io.write(b)
        r = wait_for(io, (ACK, NAK), 10000)
        if r == ACK:
            return
        if r < 0:
            raise YmodemError("no answer from the Tab5")
    raise YmodemError("too many bad blocks")


def ymodem_send(io, files, progress=None):
    """files: [(name on the card, local path)]. 'C' or 'G', as asked."""
    mode = wait_for(io, (C, G), 60000)
    if mode < 0:
        raise YmodemError("the Tab5 did not ask for a YMODEM transfer")
    streaming = mode == G
    for i, (name, path) in enumerate(files):
        size = os.path.getsize(path)
        if streaming:
            io.write(header(name, size))
        else:
            acked(io, header(name, size))
        if wait_for(io, (mode,), 10000) < 0:
            raise YmodemError("the Tab5 did not take " + name)
        seq, off = 1, 0
        with open(path, "rb") as f:
            while off < size:
                chunk = f.read(min(size - off, BATCH * 1024))
                if not chunk:
                    raise YmodemError("the file ended early: " + name)
                out = bytearray()
                for c in range(0, len(chunk), 1024):
                    rest = size - off - c
                    b = block(seq, chunk[c:c + 1024], 1024 if rest > 128 else 128)
                    seq += 1
                    if streaming:
                        out += b
                    else:
                        acked(io, b)
                if streaming:
                    if io.peek() == CAN and io.read(1000) == CAN:
                        raise YmodemError("cancelled by the Tab5")
                    io.write(bytes(out))
                off += len(chunk)
                if progress:
                    progress(i, off, size)
        for _ in range(10):
            io.write(bytes([EOT]))
            r = wait_for(io, (ACK, NAK), 10000)
            if r == ACK:
                break
            if r < 0:
                raise YmodemError("no answer after " + name)
        else:
            raise YmodemError("the Tab5 did not end " + name)
        if wait_for(io, (mode,), 10000) < 0:
            raise YmodemError("the Tab5 stopped after " + name)
    end = block(0, bytes(128), 128)     # the empty name: the batch's end
    if streaming:
        io.write(end)
        wait_for(io, (ACK,), 5000)
    else:
        acked(io, end)
    return chr(mode)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def send(port, names, base="."):
    """names (relative to base) to /sd/maps/ on the Tab5 at port. The
    number sent; a file already there to the byte is skipped."""
    io = Link(port)
    who = None
    for _ in range(12):
        r = io.ask("version", ("CONSOLE feckless", "Avoidant", "Duplicitous"), 1500)
        if r:
            who = r[-1]
            break
    if not who:
        raise SystemExit("%s: no answer to \"version\". Is the map's own .bin (not the ELF in "
                         "a launcher) or Avoidant running?" % port)
    vols = io.ask("vols", ("OK", "ERR"), 5000) or []
    sd = next((l for l in vols if l.startswith("VOL sd ")), "")
    if "mounted" not in sd:
        raise SystemExit("the Tab5 has no microSD card in")
    io.ask("mkdir " + DEST, ("OK", "ERR"), 5000)     # ERR if there already
    todo = []
    for n in names:
        n = n.replace(os.sep, "/")
        path = os.path.join(base, n)
        size = os.path.getsize(path)
        sha = sha256_file(path)
        r = io.ask("sha256 %s/%s" % (DEST, n), ("OK", "ERR"), 60000 + size // 2000)
        if r and r[-1] == "OK " + sha:
            print("%s: already on the card" % n)
            continue
        todo.append((n, path, sha, size))
    if not todo:
        return 0
    io.buf.clear()
    io.write(("rb -gf %s\n" % DEST).encode())
    ready = None
    end = time.monotonic() + 10
    while ready is None and time.monotonic() < end:
        t = io.line((end - time.monotonic()) * 1000)
        if t is None:
            break
        if t.startswith(("READY", "ERR")):
            ready = t
    if not ready:
        raise SystemExit('no answer to "rb"')
    if ready.startswith("ERR"):
        raise SystemExit("the Tab5 said: " + ready)
    t0 = time.monotonic()

    def progress(i, d, t):
        secs = time.monotonic() - t0
        print("\r  %s: %.1f of %.1f MB%s" % (todo[i][0], d / 1e6, t / 1e6,
              ", %.0f KB/s" % (d / 1e3 / secs) if secs > 2 else ""), end="", file=sys.stderr)

    ymodem_send(io, [(n, p) for n, p, _, _ in todo], progress)
    print(file=sys.stderr)
    verdict = None
    end = time.monotonic() + 10
    while verdict is None and time.monotonic() < end:
        t = io.line((end - time.monotonic()) * 1000)
        if t is None:
            break
        if t.startswith(("OK", "ERR")):
            verdict = t
    if not verdict or not verdict.startswith("OK"):
        raise SystemExit("the Tab5 did not confirm the files" + (": " + verdict if verdict else ""))
    for n, _, sha, size in todo:
        r = io.ask("sha256 %s/%s" % (DEST, n), ("OK", "ERR"), 60000 + size // 2000)
        if not r or r[-1] != "OK " + sha:
            raise SystemExit("%s: different on the card after sending" % n)
        print("%s: sent and checked" % n)
    print("# opened at the map's next start: type reboot, or power it off and on")
    return len(todo)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0].strip(),
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", help="the Tab5's USB-C port: /dev/ttyACM0, COM5, ...")
    ap.add_argument("files", nargs="+", help="paths relative to --from, kept on the card")
    ap.add_argument("--from", dest="base", default=".")
    a = ap.parse_args(argv)
    send(a.port, a.files, a.base)
    return 0


if __name__ == "__main__":
    sys.exit(main())
