#!/usr/bin/env python3
"""
planextractstest.py -- tools/plan_extracts.py on made-up places: the
outline clipped to a band of longitude, names and codes looked up, the
mainland kept, pmtiles' size line read, and a whole plan run against a
stand-in pmtiles whose sizes follow the shape's width. No Natural Earth
and no network: the countries and states are squares made up here.

SPDX-License-Identifier: MIT
"""
import contextlib
import io
import json
import os
import stat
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


def sizes():
    class R:
        def __init__(self, out):
            self.stdout, self.stderr = out, ""
    real = pe.subprocess.run
    pl = pe.Planner("pmtiles", "src", 14, 14, None, "/tmp")
    for line, gb in (("for an archive size of 7.4 kB", 7.4e-6),
                     ("for an archive size of 7.4 KB", 7.4e-6),
                     ("for an archive size of 2.5 GB", 2.5),
                     ("for an archive size of 1,234 MB", 1.234),
                     ("for an archive size of 812 B", 812e-9)):
        pe.subprocess.run = lambda *a, **k: R(line)
        try:
            got = pl.size_gb(0, 1, 0, 1)
        finally:
            pe.subprocess.run = real
        check(abs(got - gb) < 1e-12, "%r read as %r" % (line, got))


FAKE = r'''#!/usr/bin/env python3
# A stand-in pmtiles: 1 GB a degree of longitude of the shape or box.
import json, sys
args = sys.argv[1:]
w = e = None
for a in args:
    if a.startswith("--bbox="):
        w, s, e, n = map(float, a[7:].split(","))
    if a.startswith("--region="):
        g = json.load(open(a[9:]))
        xs = [p[0] for poly in g["coordinates"] for r in poly for p in r]
        w, e = min(xs), max(xs)
if args[0] == "show":
    print('{"name":"stand-in",'
          '"planetiler:osm:osmosisreplicationtime":"2026-12-03T05:00:00Z"}')
elif "--dry-run" in args:
    print("Extract transferred 1 kB for an archive size of %.3f GB" % (e - w))
else:
    open(args[2], "w").write("%r %r\n" % (w, e))
'''


def plan(d):
    with tempfile.TemporaryDirectory() as tmp:
        fake = os.path.join(tmp, "pmtiles")
        with open(fake, "w") as f:
            f.write(FAKE)
        os.chmod(fake, os.stat(fake).st_mode | stat.S_IEXEC)
        cwd = os.getcwd()
        os.chdir(tmp)
        try:
            out = io.StringIO()
            with contextlib.redirect_stdout(out), \
                    contextlib.redirect_stderr(io.StringIO()):
                rc = pe.main(["--pmtiles", fake, "--src", "x", "--zoom", "14",
                              "--region", "Oregon", "--target", "3.2",
                              "--ne-base", d, "--run"])
            check(rc == 0, "a plan for Oregon runs")
            made = sorted(f for f in os.listdir(tmp) if f.endswith(".pmtiles"))
            check(len(made) == 3
                  and made[0] == "us-or_z14_20261203_00.pmtiles",
                  "8 degrees at 3.2 GB a file is 3 files: %r" % made)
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
            check(all(e - w <= 3.2 for w, e in edges),
                  "no band over the target")
            check(not [f for f in os.listdir(tmp) if f.startswith("part")],
                  "no scratch shapes left behind")

            with contextlib.redirect_stdout(io.StringIO()) as out, \
                    contextlib.redirect_stderr(io.StringIO()):
                pe.main(["--pmtiles", fake, "--src", "x", "--zoom", "14",
                         "--minzoom", "6", "--region", "TL", "--mainland",
                         "--exfat", "--ne-base", d])
            text = out.getvalue()
            check("2 of 3 parts" in text and "1 files, 11.0 GB" in text,
                  "--mainland --exfat: one file over the mainland:\n" + text)
            check("--minzoom=6 --maxzoom=14" in text
                  and "tl_z6-14_20261203.pmtiles" in text,
                  "a zoom range, named for the region")

            msg = quiet_exit(pe.main, ["--zoom", "14", "--target", "5"])
            check(msg is not None and "--exfat" in msg,
                  "a target over FAT32's limit is refused")
        finally:
            os.chdir(cwd)


def dating():
    import datetime
    day = datetime.date(2026, 12, 4)
    with tempfile.TemporaryDirectory() as tmp:
        def fake(body):
            p = os.path.join(tmp, "pm%d" % len(os.listdir(tmp)))
            with open(p, "w") as f:
                f.write("#!/usr/bin/env python3\n" + body)
            os.chmod(p, os.stat(p).st_mode | stat.S_IEXEC)
            return p
        meta = fake('print(\'{"planetiler:osm:osmosisreplicationtime":'
                    '"2026-11-30T05:00:00Z"}\')\n')
        plain = fake('print(\'{"name":"x"}\')\n')
        broken = fake("import sys; sys.exit(1)\n")
        daily = "https://build.protomaps.com/20261201.pmtiles"
        check(pe.data_date(meta, daily, day) == "20261130",
              "the metadata's date wins over the name")
        check(pe.data_date(plain, daily, day) == "20261201",
              "a daily build's name without it")
        check(pe.data_date(broken, daily, day) == "20261201",
              "a pmtiles that fails is no date")
        check(pe.data_date(plain, "https://x/v4.pmtiles", day) == "20261204",
              "today, with neither")
        check(pe.data_date("/nonexistent/pmtiles", "a20261201.pmtiles", day)
              == "20261204", "no pmtiles at all, and digits in a word")


def main():
    with tempfile.TemporaryDirectory() as d:
        write_ne(d)
        geometry()
        lookup(d)
        sizes()
        dating()
        plan(d)
    print("planextractstest: %d checks, %d failed" % (checks, failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
