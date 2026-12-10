#!/usr/bin/env python3
"""
sim_nmea.py -- a GNSS receiver on a pty, for the desktop simulator:
ERRANT_GNSS_DEVICE=<the pty> reads it as the Cap's port.

    sim_nmea.py [--lat 40.7056 --lon -74.0149] [--seconds 60]

Prints the pty's name on the first line of stdout, then writes, once a
second, a 3D fix there: GGA, RMC, GSA and GSV for GPS and BeiDou, the
time the real UTC, the position fixed. The default is the middle of
m5tab5/test/fixture.pmtiles, whose streets are made up. tools/
screenshots.sh starts it for every picture that has a fix.

SPDX-License-Identifier: MIT
"""
import argparse
import datetime
import os
import pty
import sys
import time
import tty


def cks(body):
    c = 0
    for ch in body:
        c ^= ord(ch)
    return "$%s*%02X\r\n" % (body, c)


def dm(value, lat):
    a = abs(value)
    d = int(a)
    m = (a - d) * 60
    if lat:
        return "%02d%07.4f" % (d, m), "N" if value >= 0 else "S"
    return "%03d%07.4f" % (d, m), "E" if value >= 0 else "W"


def sentences(lat, lon, now):
    t = now.strftime("%H%M%S.00")
    d = now.strftime("%d%m%y")
    la, ns = dm(lat, True)
    lo, ew = dm(lon, False)
    out = [
        cks("GNGGA,%s,%s,%s,%s,%s,1,14,0.8,12.0,M,-34.0,M,," % (t, la, ns, lo, ew)),
        cks("GNRMC,%s,A,%s,%s,%s,%s,0.00,0.0,%s,,,A" % (t, la, ns, lo, ew, d)),
        cks("GNGSA,A,3,03,06,09,14,17,19,22,,,,,,1.4,0.8,1.1,1"),
        cks("GNGSA,A,3,07,10,21,26,28,30,33,,,,,,1.4,0.8,1.1,4"),
    ]
    gps = [(3, 61, 120, 44), (6, 33, 210, 38), (9, 18, 300, 31), (14, 72, 40, 47),
           (17, 25, 160, 35), (19, 12, 250, 28), (22, 48, 80, 42)]
    bds = [(7, 55, 130, 40), (10, 37, 230, 36), (21, 15, 310, 29), (26, 66, 20, 45),
           (28, 29, 170, 33), (30, 9, 280, 24), (33, 41, 70, 39)]
    for talker, sats in (("GP", gps), ("BD", bds)):
        pages = [sats[i:i + 4] for i in range(0, len(sats), 4)]
        for n, page in enumerate(pages, 1):
            body = "%sGSV,%d,%d,%02d" % (talker, len(pages), n, len(sats))
            for s in page:
                body += ",%02d,%02d,%03d,%02d" % s
            out.append(cks(body))
    return "".join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--lat", type=float, default=40.7056)
    ap.add_argument("--lon", type=float, default=-74.0149)
    ap.add_argument("--seconds", type=int, default=60)
    a = ap.parse_args()
    master, slave = pty.openpty()
    tty.setraw(slave)
    print(os.ttyname(slave), flush=True)
    end = time.monotonic() + a.seconds
    while time.monotonic() < end:
        now = datetime.datetime.now(datetime.timezone.utc)
        try:
            os.write(master, sentences(a.lat, a.lon, now).encode())
        except OSError:
            break
        time.sleep(1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
