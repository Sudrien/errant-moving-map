#!/usr/bin/env python3
"""tab5sendtest.py -- tools/tab5_send.py's YMODEM sender against
feckless_console's receiver, rx_host, in YMODEM-G and YMODEM, as
webymodemtest.js does for the maps page's. Skipped when rx_host cannot
be built (FECKLESS_CONSOLE=<component dir>, or a firmware build).

SPDX-License-Identifier: MIT
"""
import os
import select
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import tab5_send  # noqa: E402

fails = checks = 0


def check(ok, what):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
        print("FAIL:", what)


class PipeIO:
    """tab5_send's io on a child's stdin and stdout."""

    def __init__(self, p):
        self.p, self.buf = p, bytearray()

    def _fill(self, ms):
        r, _, _ = select.select([self.p.stdout], [], [], max(0, ms) / 1000)
        if r:
            b = os.read(self.p.stdout.fileno(), 65536)
            self.buf += b
            return bool(b)
        return False

    def read(self, ms):
        end = time.monotonic() + ms / 1000
        while not self.buf:
            left = (end - time.monotonic()) * 1000
            if left <= 0 or not self._fill(left):
                if left <= 0:
                    return -1
        return self.buf.pop(0)

    def peek(self):
        if not self.buf:
            self._fill(0)
        return self.buf[0] if self.buf else -1

    def write(self, b):
        self.p.stdin.write(b)
        self.p.stdin.flush()


def rx_host(tmp):
    dirs = [os.environ.get("FECKLESS_CONSOLE", ""),
            os.path.join(HERE, "..", "managed_components", "feckless_console")]
    comp = next((d for d in dirs if d and os.path.exists(os.path.join(d, "src", "ymodem.c"))), None)
    if not comp or not shutil.which("cc"):
        return None
    out = os.path.join(tmp, "rx_host")
    subprocess.check_call(["cc", "-O2", "-I", os.path.join(comp, "include"),
                           "-I", os.path.join(comp, "test", "fake"),
                           "-I", os.path.join(comp, "..", "feckless_storage_handler", "include"),
                           "-o", out, os.path.join(comp, "test", "rx_host.c"),
                           os.path.join(comp, "src", "ymodem.c"),
                           os.path.join(comp, "test", "fakewriter.c")])
    return out


def main():
    # header and blocks, without a receiver
    check(tab5_send.crc16(b"123456789") == 0x31C3, "CRC-16/XMODEM")
    h = tab5_send.header("8/41/a.pmtiles", 5)
    check(len(h) == 133 and h[0] == tab5_send.SOH and h[3:3 + 17] == b"8/41/a.pmtiles\x005\x00",
          "header block")
    check(len(tab5_send.header("x" * 200, 1)) == 1029, "a long name: a 1 KiB header")
    b = tab5_send.block(1, b"ab", 128)
    check(b[1] == 1 and b[2] == 0xFE and b[5:131] == bytes([0x1A]) * 126, "a short block padded")

    tmp = tempfile.mkdtemp()
    try:
        rx = rx_host(tmp)
        if not rx:
            print("skipped: feckless_console's receiver (set FECKLESS_CONSOLE=<component dir>)")
        else:
            src = os.path.join(tmp, "src")
            os.makedirs(os.path.join(src, "8", "41"))
            sizes = {"us-mi_6_20261203.pmtiles": 1, "8/41/8-41-89_12-14_20261203.pmtiles": 300000,
                     "8/41/8-41-90_12-14_20261203.pmtiles": 1024 * 3 + 100}
            for n, sz in sizes.items():
                with open(os.path.join(src, n), "wb") as f:
                    f.write(os.urandom(sz))
            for mode in (["-g"], []):
                dst = os.path.join(tmp, "dst" + "".join(mode))
                os.makedirs(dst)
                p = subprocess.Popen([rx, "-f"] + mode + [dst], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                try:
                    got = tab5_send.ymodem_send(PipeIO(p), [(n, os.path.join(src, n)) for n in sizes])
                    err = None
                except Exception as e:  # noqa: BLE001
                    got, err = None, e
                p.stdin.close()
                p.wait(10)
                tag = "rx_host " + ("".join(mode) or "(C)")
                check(err is None, "%s: %s %s" % (tag, err, p.stderr.read().decode().strip()))
                check(got == ("G" if mode else "C"), "%s: mode %r" % (tag, got))
                for n in sizes:
                    a, d = os.path.join(src, n), os.path.join(dst, n)
                    check(os.path.exists(d) and open(a, "rb").read() == open(d, "rb").read(),
                          "%s: %s the same" % (tag, n))
    finally:
        shutil.rmtree(tmp)
    print("tab5sendtest: %d checks, %d failures" % (checks, fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
