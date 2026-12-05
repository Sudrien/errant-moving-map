#!/usr/bin/env python3
"""
planextractstest.py -- tools/plan_extracts.py on made-up places: the
outline clipped to a band of longitude, names and codes looked up, the
mainland kept; a made-up archive, with leaf directories, shared tiles
and runs, sized from one walk of its index, only the leaves a region
needs read; and a whole plan run with a stand-in pmtiles that is asked
only for the extracts. No Natural Earth and no network: the countries
and states are squares made up here.

SPDX-License-Identifier: MIT
"""
import contextlib
import gzip
import io
import json
import os
import stat
import struct
import sys
import tempfile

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
    sq = [square(0, 0, 10, 10)]
    part = pe.clip_lon(sq, 2, 5)
    check(pe.bounds(part) == (2, 0, 5, 10), "a square clipped to 2..5")
    check(pe.clip_lon(sq, 20, 30) == [], "nothing east of the square")
    check(pe.bounds(pe.clip_lon(sq, -5, 50)) == (0, 0, 10, 10),
          "a band wider than the square leaves it whole")
    tri = [[[0, 0], [10, 0], [0, 10], [0, 0]]]
    w, s, e, n = pe.bounds(pe.clip_lon([tri], 5, 10))
    check((w, e) == (5, 5 + 5) and abs(n - 5) < 1e-9,
          "a triangle's east half is 5 high at lon 5: %r" % ((w, s, e, n),))
    holed = [square(0, 0, 10, 10)[0], [[1, 1], [2, 1], [2, 2], [1, 2], [1, 1]]]
    check(len(pe.clip_lon([holed], 5, 10)[0]) == 1,
          "a hole outside the band goes")
    check(len(pe.clip_lon([holed], 0, 5)[0]) == 2,
          "a hole inside the band stays")
    for poly in pe.clip_lon([holed], 0, 5):
        for ring in poly:
            check(ring[0] == ring[-1], "a clipped ring is closed")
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


def synthetic(path, box=(-130, 38, -110, 50), zooms=(6, 10), leaf=64):
    """A clustered archive of made-up tiles over box: every fifth tile the
    same "sea" content, runs folded, leaf directories of `leaf` entries.
    Returns (data length, sea length, {tile id: (off, len)})."""
    tiles = []
    for z in range(zooms[0], zooms[1] + 1):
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
    h[100], h[101] = zooms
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

        # the world: every content once
        cols = pe.column_bytes(ix, 6, 10, None, -85, 85)
        check(sum(cols.values()) == data_len,
              "the whole archive counts every content once: %d of %d"
              % (sum(cols.values()), data_len))

        # a region: only the leaves it can be in, a few requests
        src = Counting(path)
        ix = pe.Index(path, source=src)
        ore = [square(-124, 42, -116, 46)]
        before = src.bytes
        cols = pe.column_bytes(ix, 6, 10, ore, -85, 85)
        check(src.bytes - before < dir_len,
              "the region reads part of the index: %d of %d bytes"
              % (src.bytes - before, dir_len))
        check(src.calls < 2 + len(ix.root) // 2,
              "neighbouring leaves in one request: %d requests for %d leaves"
              % (src.calls, len(ix.root)))
        want = set(pe.wanted_ids(ore, 6, 10))
        uniq = {}
        for tid, (off, ln) in where.items():
            if tid in want:
                uniq[off] = ln
        truth = sum(uniq.values())
        got = sum(cols.values())
        check(truth - sea_len <= got <= truth,
              "the region's bytes: %d, the tiles say %d" % (got, truth))
        # the bands: under the target, meeting, held to whole columns
        bands = pe.plan_columns(cols, 10, got / 3.5)
        check(len(bands) >= 3, "split into %d bands" % len(bands))
        check(bands[0][0] == -180 and bands[-1][1] == 180,
              "the first and last bands run to the edges")
        check(all(a[1] == b[0] for a, b in zip(bands, bands[1:])),
              "each band starts where the last ended")
        check(all(g <= got / 3.5 for _, _, g in bands),
              "no band over the target")
        check(abs(sum(g for _, _, g in bands) - got) < 1,
              "the bands add up to the whole")
        n = 1 << 10
        check(all(abs(pe.lon_to_x(w, n) - round(pe.lon_to_x(w, n))) < 1e-6
                  for w, _, _ in bands), "cut on column edges")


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


FAKE = r'''#!/usr/bin/env python3
# A stand-in pmtiles for the extracts: logs its arguments, writes the
# band's edges into the output.
import json, os, sys
args = sys.argv[1:]
with open(os.environ["FAKE_LOG"], "a") as f:
    f.write(" ".join(args) + "\n")
w = e = None
for a in args:
    if a.startswith("--bbox="):
        w, s, e, n = map(float, a[7:].split(","))
    if a.startswith("--region="):
        g = json.load(open(a[9:]))
        xs = [p[0] for poly in g["coordinates"] for r in poly for p in r]
        w, e = min(xs), max(xs)
open(args[2], "w").write("%r %r\n" % (w, e))
'''


def plan(d):
    with tempfile.TemporaryDirectory() as tmp:
        fake = os.path.join(tmp, "pmtiles")
        with open(fake, "w") as f:
            f.write(FAKE)
        os.chmod(fake, os.stat(fake).st_mode | stat.S_IEXEC)
        src = os.path.join(tmp, "src.pmtiles")
        synthetic(src)
        log = os.path.join(tmp, "log")
        os.environ["FAKE_LOG"] = log
        cwd = os.getcwd()
        os.chdir(tmp)
        try:
            out = io.StringIO()
            with contextlib.redirect_stdout(out), \
                    contextlib.redirect_stderr(io.StringIO()):
                rc = pe.main(["--pmtiles", fake, "--src", src, "--zoom", "10",
                              "--minzoom", "6", "--region", "Oregon",
                              "--target", "0.00006", "--ne-base", d, "--run"])
            text = out.getvalue()
            check(rc == 0, "a plan for Oregon runs")
            made = sorted(f for f in os.listdir(tmp)
                          if f.endswith(".pmtiles") and f != "src.pmtiles")
            check(len(made) >= 2
                  and made[0] == "us-or_z6-10_20261203_00.pmtiles",
                  "split, dated from the metadata: %r" % made)
            with open(log) as f:
                calls = f.read().splitlines()
            check(len(calls) == len(made) and
                  all(c.startswith("extract ") for c in calls),
                  "pmtiles is run only for the extracts: %r" % calls)
            check(not any("--dry-run" in c for c in calls),
                  "and never with --dry-run")
            edges = []
            for name in made:
                with open(os.path.join(tmp, name)) as f:
                    edges.append(tuple(float(x) for x in f.read().split()))
                check(os.path.exists(name[:-8] + ".geojson"),
                      "%s's shape is kept beside it" % name)
            check(edges[0][0] == -124 and edges[-1][1] == -116,
                  "the bands span the state: %r" % edges)
            check(all(a[1] == b[0] for a, b in zip(edges, edges[1:])),
                  "each band starts where the last ended")

            os.remove(log)
            with contextlib.redirect_stdout(io.StringIO()) as out, \
                    contextlib.redirect_stderr(io.StringIO()):
                pe.main(["--pmtiles", fake, "--src", src, "--zoom", "10",
                         "--minzoom", "6", "--region", "US-OR", "--exfat",
                         "--ne-base", d])
            text = out.getvalue()
            check("1 files" in text and "us-or_z6-10_20261203.pmtiles" in text
                  and "--minzoom=6 --maxzoom=10" in text,
                  "--exfat: one file, a zoom range:\n" + text)
            check(not os.path.exists(log), "planning alone runs no pmtiles")

            msg = quiet_exit(pe.main, ["--zoom", "14", "--target", "5"])
            check(msg is not None and "--exfat" in msg,
                  "a target over FAT32's limit is refused")
            msg = quiet_exit(pe.main, ["--pmtiles", fake, "--src", src,
                                       "--zoom", "14"])
            check(msg is not None and "stops at zoom 10" in msg,
                  "a source short of the zoom is refused: %r" % msg)
        finally:
            os.chdir(cwd)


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
