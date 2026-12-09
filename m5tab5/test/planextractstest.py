#!/usr/bin/env python3
"""
planextractstest.py -- tools/plan_extracts.py on made-up places: names
and codes looked up, the mainland kept; a made-up archive, with leaf
directories, shared tiles and runs, its tiles collected reading only the
leaves a region needs; and a whole run writing grid pieces (0075), each
tile in its piece and byte for byte, then a second run that keeps them.
No Natural Earth and no network: the countries and states are squares
made up here.

SPDX-License-Identifier: MIT
"""
import contextlib
import gzip
import io
import json
import os
import struct
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
import plan_extracts as pe  # noqa: E402

checks = failures = 0


def check(ok, what):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("FAIL: " + what)


def square(w, s, e, n):
    return [[[w, s], [e, s], [e, n], [w, n], [w, s]]]


def feature(props, polys):
    return {"type": "Feature", "properties": props,
            "geometry": {"type": "MultiPolygon", "coordinates": polys}}


def write_ne(d):
    countries = [
        # France's ISO_A2 is -99 in Natural Earth; ISO_A2_EH carries it.
        feature({"NAME": "Testland", "NAME_LONG": "Republic of Testland",
                 "ISO_A2": "-99", "ISO_A2_EH": "TL", "ADM0_A3": "TLD"},
                [square(0, 0, 10, 10), square(10.5, 0, 11, 1),
                 square(60, 0, 61, 1)]),
        feature({"NAME": "Georgia", "ISO_A2": "GE", "ADM0_A3": "GEO"},
                [square(40, 40, 46, 43)]),
        feature({"NAME": "United States of America", "ISO_A2": "US",
                 "ADM0_A3": "USA"}, [square(-120, 30, -80, 48)]),
    ]
    states = [
        feature({"name": "Georgia", "admin": "United States of America",
                 "adm0_a3": "USA", "iso_3166_2": "US-GA"},
                [square(-85, 30, -81, 35)]),
        feature({"name": "Oregon", "admin": "United States of America",
                 "adm0_a3": "USA", "iso_3166_2": "US-OR"},
                [square(-124, 42, -116, 46)]),
        feature({"name": "North", "admin": "Testland", "adm0_a3": "TLD",
                 "iso_3166_2": "TL-N", "name_alt": "Nord|Norte"},
                [square(0, 5, 10, 10)]),
        feature({"name": "North", "admin": "Otherland", "adm0_a3": "OTL",
                 "iso_3166_2": "OT-N"}, [square(70, 5, 80, 10)]),
    ]
    for name, feats in ((pe.NE_ADMIN0, countries), (pe.NE_ADMIN1, states)):
        with open(os.path.join(d, name), "w") as f:
            json.dump({"type": "FeatureCollection", "features": feats}, f)


def quiet_exit(fn, *args):
    """The SystemExit message, or None if fn returned."""
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            fn(*args)
    except SystemExit as e:
        return str(e)
    return None


def geometry():
    many = [square(0, 0, 10, 10), square(10.5, 0, 11, 1),
            square(13, 0, 14, 1), square(60, 0, 61, 1)]
    check(pe.bounds(pe.mainland(many, 2.0)) == (0, 0, 11, 10),
          "the mainland: the big part and the island 0.5 away, not 3 or 50")
    one = {"type": "Polygon", "coordinates": square(0, 0, 1, 1)}
    check(pe.polygons_of(one) == [square(0, 0, 1, 1)],
          "a Polygon is one polygon")


def lookup(d):
    lab, polys = pe.find_region("TL", d)
    check(lab == "Republic of Testland (TL)" and len(polys) == 3,
          "a country by ISO_A2_EH when ISO_A2 is -99: %r" % lab)
    check(pe.find_region("  testland ", d)[0].startswith("Republic"),
          "a country by name, case and spaces aside")
    check(pe.find_region("Georgia", d)[0] == "Georgia (GE)",
          "a country beats a state of its name")
    check(pe.find_region("US-GA", d)[0].endswith("(US-GA)"),
          "a state by its code")
    check(pe.find_region("Georgia, USA", d)[0].endswith("(US-GA)"),
          "a state by name and country code")
    check(pe.find_region("georgia, united states of america", d)[0]
          .endswith("(US-GA)"), "a state by name and country name")
    check(pe.find_region("Oregon", d)[0].endswith("(US-OR)"),
          "a state by name alone")
    check(pe.find_region("Norte", d)[0].endswith("(TL-N)"),
          "a state by one of its alternative names")
    msg = quiet_exit(pe.find_region, "North", d)
    check(msg is not None and "TL-N" in msg and "OT-N" in msg,
          "two states of one name are both named: %r" % msg)
    msg = quiet_exit(pe.find_region, "Atlantis", d)
    check(msg is not None and "no country or state" in msg,
          "an unknown name says so")
    with contextlib.redirect_stdout(io.StringIO()):
        rows = pe.list_states("USA", d)
    check(rows == [("US-GA", "Georgia"), ("US-OR", "Oregon")],
          "--list gives a country's states in code order: %r" % rows)


def varint(out, v):
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)


def serialize(entries):
    """A PMTiles directory, gzip-compressed: (tile id, run, off, len)."""
    out = bytearray()
    varint(out, len(entries))
    last = 0
    for e in entries:
        varint(out, e[0] - last)
        last = e[0]
    for e in entries:
        varint(out, e[1])
    for e in entries:
        varint(out, e[3])
    for i, e in enumerate(entries):
        if i and e[2] == entries[i - 1][2] + entries[i - 1][3]:
            varint(out, 0)
        else:
            varint(out, e[2] + 1)
    return gzip.compress(bytes(out))


def synthetic(path, box=(-120.5, 43.6, -119.2, 44.4), zooms=(6, 12, 13, 14), leaf=64):
    """A clustered archive of made-up tiles over box: every fifth tile the
    same "sea" content, runs folded, leaf directories of `leaf` entries.
    Returns (data length, sea length, {tile id: (off, len)})."""
    tiles = []
    for z in zooms:
        n = 1 << z
        x0, x1 = int(pe.lon_to_x(box[0], n)), int(pe.lon_to_x(box[2], n))
        y0, y1 = int(pe.lat_to_y(box[3], n)), int(pe.lat_to_y(box[1], n))
        for x in range(x0, x1 + 1):
            for y in range(y0, y1 + 1):
                tiles.append((pe.fwt.zxy_to_tileid(z, x, y), z, x, y))
    tiles.sort()
    sea = b"sea" * 50
    data, where, entries, sea_off = bytearray(), {}, [], None
    for tid, z, x, y in tiles:
        if (x + y) % 5 == 0:
            if sea_off is None:
                sea_off = len(data)
                data += sea
            off, ln = sea_off, len(sea)
        else:
            body = (b"%d/%d/%d " % (z, x, y)) * (20 + (x * 7 + y) % 50)
            off, ln = len(data), len(body)
            data += body
        where[tid] = (off, ln)
        if entries and entries[-1][2] == off and \
                entries[-1][0] + entries[-1][1] == tid:
            entries[-1][1] += 1
        else:
            entries.append([tid, 1, off, ln])
    leaves, root = bytearray(), []
    for i in range(0, len(entries), leaf):
        b = serialize(entries[i:i + leaf])
        root.append((entries[i][0], 0, len(leaves), len(b)))
        leaves += b
    rootb = serialize(root)
    meta = gzip.compress(json.dumps(
        {"name": "synthetic",
         "planetiler:osm:osmosisreplicationtime": "2026-12-03T05:00:00Z"}
    ).encode())
    h = bytearray(127)
    h[0:8] = b"PMTiles\x03"
    root_off = 127
    meta_off = root_off + len(rootb)
    leaf_off = meta_off + len(meta)
    data_off = leaf_off + len(leaves)
    struct.pack_into("<8Q", h, 8, root_off, len(rootb), meta_off, len(meta),
                     leaf_off, len(leaves), data_off, len(data))
    struct.pack_into("<3Q", h, 72, len(tiles), len(entries), 0)
    h[96], h[97], h[98], h[99] = 1, 2, 2, 1
    h[100], h[101] = min(zooms), max(zooms)
    struct.pack_into("<4i", h, 102, *(int(v * 1e7) for v in
                                       (box[0], box[1], box[2], box[3])))
    with open(path, "wb") as f:
        f.write(bytes(h) + rootb + meta + bytes(leaves) + bytes(data))
    return len(data), len(sea), where, len(rootb) + len(leaves)


class Counting:
    """fetch_worldtile.Source over a file, counting requests and bytes."""

    def __init__(self, path):
        self.path, self.url, self.calls, self.bytes = path, None, 0, 0

    def read(self, off, n):
        self.calls += 1
        with open(self.path, "rb") as f:
            f.seek(off)
            b = f.read(n)
        self.bytes += len(b)
        if len(b) != n:
            raise IOError("short")
        return b


def index_walk(d):
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "s.pmtiles")
        data_len, sea_len, where, dir_len = synthetic(path)
        ix = pe.Index(path)
        check(ix.meta.get("name") == "synthetic", "metadata read")
        check(len(ix.root) > 10 and all(e[1] == 0 for e in ix.root),
              "the root is leaf pointers: %d" % len(ix.root))
        # one piece's tiles: only the leaves it can be in, a few requests
        src = Counting(path)
        ix = pe.Index(path, source=src)
        n = 1 << 8
        x, y = int(pe.lon_to_x(-120, n)), int(pe.lat_to_y(44, n))
        before = src.bytes
        ids = pe.piece_ids(x, y)
        check(len(ids) == 4352, "a piece's ids: zoom 12 and 14, %d" % len(ids))
        got = pe.collect(ix, ids)
        check(src.bytes - before < dir_len,
              "one piece reads part of the index: %d of %d bytes"
              % (src.bytes - before, dir_len))
        truth = sorted((t, where[t][0], where[t][1]) for t in ids if t in where)
        check(got == truth, "collected: every tile of the piece the build has, "
              "%d of %d" % (len(got), len(truth)))


def ids_and_cover():
    for z, x, y in ((0, 0, 0), (1, 1, 0), (5, 17, 9), (14, 4823, 6160)):
        check(pe.tileid_to_zxy(pe.fwt.zxy_to_tileid(z, x, y)) == (z, x, y),
              "tile id %d/%d/%d round trip" % (z, x, y))
    n = 1024
    box = [[[[pe.x_to_lon(100.2, n), 0], [pe.x_to_lon(104.8, n), 0],
             [pe.x_to_lon(104.8, n), 1], [pe.x_to_lon(100.2, n), 1],
             [pe.x_to_lon(100.2, n), 0]]]]
    c = pe.cover(box, 10)
    xs = {x for spans in c.values() for a, b in spans for x in range(a, b + 1)}
    check(min(xs) == 99 and max(xs) == 105, "the cover has its ring: %r"
          % ((min(xs), max(xs)),))


def plan(d):
    with tempfile.TemporaryDirectory() as tmp:
        src = os.path.join(tmp, "src.pmtiles")
        _, _, where, _ = synthetic(src)
        out = os.path.join(tmp, "card")
        args = ["--src", src, "--region", "Oregon", "--ne-base", d, "--out", out]
        with contextlib.redirect_stdout(io.StringIO()) as o, \
                contextlib.redirect_stderr(io.StringIO()):
            rc = pe.main(args)
        check(rc == 0 and "--run" in o.getvalue() and not os.path.exists(out),
              "without --run, only the plan")
        with contextlib.redirect_stdout(io.StringIO()) as o, \
                contextlib.redirect_stderr(io.StringIO()):
            rc = pe.main(args + ["--run"])
        check(rc == 0, "a run for Oregon")
        made = sorted(os.path.relpath(os.path.join(r, f), out)
                      for r, _, fs in os.walk(out) for f in fs)
        check("us-or_6_20261203.pmtiles" in made,
              "the names file at the top, dated from the metadata: %r" % made)
        pieces = [m for m in made if m.startswith("8" + os.sep)]
        check(len(pieces) >= 2 and not any(m.endswith(".part") for m in made),
              "pieces, no .part left: %r" % pieces)
        bad = misplaced = seen = 0
        for m in pieces:
            _, col, name = m.split(os.sep)
            x, y = (int(v) for v in name.split("_")[0].split("-")[1:3])
            check(name == "8-%d-%d_12-14_20261203.pmtiles" % (x, y) and col == str(x),
                  "a piece's name and folder: %s" % m)
            fsrc = pe.fwt.Source(path=os.path.join(out, m))
            h = pe.fwt.header(fsrc)
            with open(os.path.join(out, m), "rb") as f:
                hb = f.read(127)
            check(hb[100] == 12 and hb[101] == 14, "%s: z12-14 in its header" % m)
            ix = pe.Index(os.path.join(out, m))
            have = {t for t, _, _ in pe.collect(ix, pe.piece_ids(x, y))}
            for tid, (off, ln) in where.items():
                z, tx, ty = pe.tileid_to_zxy(tid)
                mine = z in (12, 14) and tx >> (z - 8) == x and ty >> (z - 8) == y
                if mine != (tid in have):
                    misplaced += 1
                if mine and seen % 9 == 0:
                    with open(src, "rb") as f:
                        f.seek(pe.Index(src).data_off + off)
                        want = f.read(ln)
                    if pe.fwt.tile(fsrc, z, tx, ty) != want:
                        bad += 1
                seen += mine
            del h
        check(misplaced == 0, "%d tiles in the wrong piece or missing" % misplaced)
        check(bad == 0 and seen > 1000, "%d of the checked tiles differ (%d in pieces)" % (bad, seen))
        # a second later, as CI's runs are: nothing in a file may depend on
        # when it was made, or its size changes and it is fetched again
        time.sleep(1.1)
        with contextlib.redirect_stdout(io.StringIO()) as o, \
                contextlib.redirect_stderr(io.StringIO()):
            pe.main(args + ["--run"])
        check("0 written, %d already there" % len(made) in o.getvalue(),
              "again: every file kept, nothing written:\n" + o.getvalue()[-200:])
        # around a place: the four pieces round it, and nothing else
        out2 = os.path.join(tmp, "here")
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            rc = pe.main(["--src", src, "--around", "44.0,-119.9", "--out", out2, "--run"])
        got = sorted(os.path.relpath(os.path.join(r, f), out2) for r, _, fs in os.walk(out2) for f in fs)
        cells = pe.around_cells(44.0, -119.9)
        check(rc == 0 and sum(len(v) for v in cells.values()) == 4, "around: four cells %r" % cells)
        check(len([g for g in got if g.startswith("8")]) <= 4 and
              any(g.startswith("around-44-000-119-900_6_") for g in got),
              "around: at most the four pieces, and a names file: %r" % got)
        n = 1 << 8
        fx, fy = pe.lon_to_x(-119.9, n), pe.lat_to_y(44.0, n)
        xs = sorted(cells)
        ys = cells[xs[0]]
        check(xs[0] + 0.5 <= fx <= xs[1] + 0.5 and ys[0] + 0.5 <= fy <= ys[1] + 0.5,
              "the place is within the middle of the block")
        short = os.path.join(tmp, "short.pmtiles")
        synthetic(short, zooms=(6, 12))
        msg = quiet_exit(pe.main, ["--src", short, "--region", "Oregon", "--ne-base", d])
        check(msg is not None and "stops at zoom 12" in msg,
              "a source short of zoom 14 is refused: %r" % msg)


def dating():
    import datetime
    day = datetime.date(2026, 12, 4)
    meta = {"planetiler:osm:osmosisreplicationtime": "2026-11-30T05:00:00Z"}
    daily = "https://build.protomaps.com/20261201.pmtiles"
    check(pe.data_date(meta, daily, day) == "20261130",
          "the metadata's date wins over the name")
    check(pe.data_date({"name": "x"}, daily, day) == "20261201",
          "a daily build's name without it")
    check(pe.data_date(None, daily, day) == "20261201", "no metadata")
    check(pe.data_date({}, "https://x/v4.pmtiles", day) == "20261204",
          "today, with neither")
    check(pe.data_date({}, "a20261201.pmtiles", day) == "20261204",
          "digits in a word are not a date")


def main():
    with tempfile.TemporaryDirectory() as d:
        write_ne(d)
        geometry()
        lookup(d)
        ids_and_cover()
        index_walk(d)
        dating()
        plan(d)
    print("planextractstest: %d checks, %d failed" % (checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
