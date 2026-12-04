#!/usr/bin/env python3
"""
plan_extracts.py -- plan `pmtiles extract` runs for the card: the whole
world or one named country or state, cut into files that each fit
FAT32's 4 GiB limit.

    plan_extracts.py --zoom 14
    plan_extracts.py --zoom 14 --region "Oregon"
    plan_extracts.py --minzoom 6 --zoom 14 --region US-OR --run
    plan_extracts.py --zoom 14 --region PT --exfat
    plan_extracts.py --zoom 14 --region my-area.geojson
    plan_extracts.py --list "United States"

original/plan-extracts.py with one thing added, a region. Without one
it does what that did: bands of longitude over the whole world, each
band's east edge found by binary search on `pmtiles extract --dry-run`,
which reports the size without downloading. Longitude bands because the
device picks an archive by the bounding box in its header (0005), and a
band is exactly that shape.

**--region** takes an ISO code (PT, US-OR, CA-BC), a country or state
name, or a GeoJSON file of your own. Names and codes come from Natural
Earth's 1:10m admin-0 (countries) and admin-1 (states and provinces),
public domain, downloaded once into ~/.cache/errant-map/. The outline,
not its bounding box, goes to `pmtiles extract --region`, so Chile is
not mostly Argentina and the Pacific. Each band gets the outline clipped
to its own longitudes, written beside the output as <file>.geojson so
the printed commands run later as they stand; the archive header's
bounding box is then that piece's.

No buffer is put round the outline. `pmtiles extract --region` takes
every tile the outline touches at --zoom, so a road along the border is
in the tile that holds the border; a z14 tile is about 2.4 km at the
equator.

**--exfat** skips the banding and plans one file, of any size.

**File names** carry the date of the map data, as the maps page's do
(us-or_z6-14_20261203_00.pmtiles): the OpenStreetMap date in the build's
metadata (`pmtiles show --metadata`), else a daily build's own name, else
today. The map asks the newest file first (0053). --prefix replaces the
whole prefix, date included.

Standard library only. Needs `pmtiles`
(https://github.com/protomaps/go-pmtiles) for the sizes and the extracts.

SPDX-License-Identifier: MIT
"""

import argparse
import datetime
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.request

# src: original/plan-extracts.py SRC_DEFAULT. README.md asks that the
# Protomaps bucket not be hotlinked for regular use; pass --src for a copy
# of your own.
SRC_DEFAULT = "https://build.protomaps.com/20260807.pmtiles"

# src: original/plan-extracts.py --target help: 4.29 GB is 2^32 bytes, the
# FAT32 file limit; 3.2 leaves room because the search stops close, not exact.
FAT32_GB = 4.29
TARGET_DEFAULT = 3.2

# src: Natural Earth 10m cultural vectors, the GeoJSON conversions kept
# in nvkelso/natural-earth-vector (naturalearthdata.com links there).
NE_BASE = ("https://raw.githubusercontent.com/nvkelso/natural-earth-vector/"
           "master/geojson/")
NE_ADMIN0 = "ne_10m_admin_0_countries.geojson"
NE_ADMIN1 = "ne_10m_admin_1_states_provinces.geojson"

# src: original/plan-extracts.py: 8 halvings of up to 360 degrees is ~1.4
# degrees, finer than the size difference between neighbouring bands.
SEARCH_STEPS = 8
# Chosen, not measured: 2 degrees keeps Norway's and Croatia's coastal
# islands and drops what is a ferry or a flight away.
MAINLAND_NEAR = 2.0
# src: original/plan-extracts.py, its loop guard.
MAX_BANDS = 40


# ---------------------------------------------------------------- geometry

def polygons_of(geom):
    """A Polygon or MultiPolygon as a list of polygons, each a list of
    rings, each a list of [lon, lat]."""
    t = geom.get("type")
    if t == "Polygon":
        return [geom["coordinates"]]
    if t == "MultiPolygon":
        return list(geom["coordinates"])
    if t == "Feature":
        return polygons_of(geom["geometry"])
    if t == "FeatureCollection":
        out = []
        for f in geom["features"]:
            out += polygons_of(f)
        return out
    if t == "GeometryCollection":
        out = []
        for g in geom["geometries"]:
            out += polygons_of(g)
        return out
    raise ValueError("not an area: %s" % t)


def bounds(polys):
    """west, south, east, north of every point, or None for nothing."""
    xs = [p[0] for poly in polys for ring in poly for p in ring]
    ys = [p[1] for poly in polys for ring in poly for p in ring]
    if not xs:
        return None
    return min(xs), min(ys), max(xs), max(ys)


def ring_area(ring):
    """Shoelace area in square degrees: only to rank the parts."""
    return abs(sum(a[0] * b[1] - b[0] * a[1]
                   for a, b in zip(ring, ring[1:] + ring[:1]))) / 2


def mainland(polys, near):
    """The largest part and every part whose box comes within `near`
    degrees of its box: Norway's coast and Lofoten, without Svalbard,
    Jan Mayen and Bouvet Island; Portugal without the Azores."""
    big = max(polys, key=lambda p: ring_area(p[0]))
    w, s, e, n = bounds([big])
    keep = []
    for p in polys:
        pw, ps, pe, pn = bounds([p])
        if pe >= w - near and pw <= e + near and \
                pn >= s - near and ps <= n + near:
            keep.append(p)
    return keep


def _clip_ring(ring, x, keep_east):
    """Sutherland-Hodgman against the line lon = x. A convex window, so
    each ring stays one ring; a concave coast may get edges along x of
    no area, which pmtiles' cover of the shape does not mind."""
    inside = (lambda p: p[0] >= x) if keep_east else (lambda p: p[0] <= x)
    pts = ring[:-1] if len(ring) > 1 and ring[0] == ring[-1] else ring
    out = []
    for i, cur in enumerate(pts):
        prev = pts[i - 1]
        ci, pi = inside(cur), inside(prev)
        if ci != pi:
            t = (x - prev[0]) / (cur[0] - prev[0])
            out.append([x, prev[1] + t * (cur[1] - prev[1])])
        if ci:
            out.append([cur[0], cur[1]])
    if len(out) < 3:
        return None
    out.append(list(out[0]))
    return out


def clip_lon(polys, west, east):
    """The part of polys between two longitudes. A polygon whose outer
    ring vanishes goes; a hole that vanishes goes alone."""
    out = []
    for poly in polys:
        rings = []
        for i, ring in enumerate(poly):
            r = _clip_ring(ring, west, True)
            r = r and _clip_ring(r, east, False)
            if r is None:
                if i == 0:
                    break
                continue
            rings.append(r)
        if rings:
            out.append(rings)
    return out


def as_geojson(polys):
    return {"type": "MultiPolygon", "coordinates": polys}


# ---------------------------------------------------------------- regions

def cache_dir():
    d = os.environ.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache")
    return os.path.join(d, "errant-map")


def natural_earth(name, base=NE_BASE):
    """A Natural Earth layer, from the cache or fetched into it once."""
    if os.path.isdir(base):
        path = os.path.join(base, name)
    else:
        path = os.path.join(cache_dir(), name)
        if not os.path.exists(path):
            os.makedirs(cache_dir(), exist_ok=True)
            print("fetching %s%s (once, into %s)" % (base, name, cache_dir()),
                  file=sys.stderr)
            tmp = path + ".part"
            with urllib.request.urlopen(base + name) as r, \
                    open(tmp, "wb") as f:
                while True:
                    b = r.read(1 << 16)
                    if not b:
                        break
                    f.write(b)
            os.replace(tmp, path)
    with open(path, encoding="utf-8") as f:
        return json.load(f)["features"]


def _p(f, *keys):
    """The first of these properties that is set, as text."""
    props = f.get("properties") or {}
    for k in keys:
        for kk in (k, k.upper(), k.lower()):
            v = props.get(kk)
            if v not in (None, "", "-99", -99):
                return str(v)
    return ""


def country_label(f):
    return "%s (%s)" % (_p(f, "NAME_LONG", "NAME"),
                        _p(f, "ISO_A2_EH", "ISO_A2", "ADM0_A3"))


def state_label(f):
    return "%s, %s (%s)" % (_p(f, "name_en", "name"), _p(f, "admin"),
                            _p(f, "iso_3166_2"))


def country_keys(f):
    # ISO_A2 is -99 for France and Norway in Natural Earth; ISO_A2_EH is set.
    return {_p(f, k).casefold() for k in
            ("ISO_A2_EH", "ISO_A2", "ISO_A3_EH", "ISO_A3", "ADM0_A3",
             "NAME", "NAME_LONG", "NAME_EN", "ADMIN", "FORMAL_EN")} - {""}


def state_keys(f):
    keys = {_p(f, k).casefold() for k in
            ("iso_3166_2", "name", "name_en", "name_alt")} - {""}
    # name_alt is "A|B" in Natural Earth.
    for k in list(keys):
        keys |= {x.strip() for x in k.split("|")}
    # "Oregon, United States" and "US-OR" style, with the country spelt out.
    country = {_p(f, k).casefold() for k in ("admin", "adm0_a3", "iso_a2")}
    country -= {""}
    for n in {_p(f, "name").casefold(), _p(f, "name_en").casefold()} - {""}:
        keys |= {"%s, %s" % (n, c) for c in country}
    return keys


def find_region(query, base=NE_BASE):
    """(label, polygons) for a GeoJSON file, an ISO code or a name.
    A country beats a state of the same name: "Georgia" is the country,
    "Georgia, United States" or US-GA the state."""
    if os.path.exists(query):
        with open(query, encoding="utf-8") as f:
            name = os.path.splitext(os.path.basename(query))[0]
            return name, polygons_of(json.load(f))
    q = " ".join(query.split()).casefold()
    countries = [f for f in natural_earth(NE_ADMIN0, base)
                 if q in country_keys(f)]
    if len(countries) == 1:
        return country_label(countries[0]), polygons_of(countries[0])
    states = []
    if not countries:
        states = [f for f in natural_earth(NE_ADMIN1, base)
                  if q in state_keys(f)]
    if not countries and not states and "," in q:
        # "Georgia, United States": the country part matched as a country.
        sq, cq = (x.strip() for x in q.rsplit(",", 1))
        a3 = {_p(f, "ADM0_A3") for f in natural_earth(NE_ADMIN0, base)
              if cq in country_keys(f)}
        states = [f for f in natural_earth(NE_ADMIN1, base)
                  if _p(f, "adm0_a3") in a3 and sq in state_keys(f)]
    if len(states) == 1:
        return state_label(states[0]), polygons_of(states[0])
    found = [country_label(f) for f in countries] + \
            [state_label(f) for f in states]
    if not found:
        raise SystemExit("no country or state called %r; try its ISO code, "
                         "or --list COUNTRY for its states" % query)
    raise SystemExit("%r could be any of:\n  %s\nname one by its code"
                     % (query, "\n  ".join(sorted(found))))


def list_states(query, base=NE_BASE):
    q = " ".join(query.split()).casefold()
    countries = [f for f in natural_earth(NE_ADMIN0, base)
                 if q in country_keys(f)]
    if not countries:
        raise SystemExit("no country called %r" % query)
    a3 = {_p(f, "ADM0_A3") for f in countries}
    rows = sorted((_p(f, "iso_3166_2"), _p(f, "name_en", "name"))
                  for f in natural_earth(NE_ADMIN1, base)
                  if _p(f, "adm0_a3") in a3)
    for code, name in rows:
        print("%-8s %s" % (code, name))
    return rows


# ---------------------------------------------------------------- pmtiles

class Planner:
    """Sizes from `pmtiles extract --dry-run`, for a box or a shape."""

    def __init__(self, pmtiles, src, minzoom, maxzoom, polys, tmpdir):
        self.pmtiles, self.src = pmtiles, src
        self.minzoom, self.maxzoom = minzoom, maxzoom
        self.polys, self.tmpdir, self.n = polys, tmpdir, 0

    def area_args(self, west, east, south, north, path=None):
        """--bbox for the world, --region with the clipped shape otherwise,
        written to path or a scratch file. None when the shape has nothing
        between these longitudes."""
        if self.polys is None:
            return ["--bbox=%.4f,%s,%.4f,%s" % (west, south, east, north)]
        part = clip_lon(self.polys, west, east)
        if not part:
            return None
        if path is None:
            self.n += 1
            path = os.path.join(self.tmpdir, "part%03d.geojson" % self.n)
        with open(path, "w") as f:
            json.dump(as_geojson(part), f)
        return ["--region=" + path]

    def command(self, out, area):
        return [self.pmtiles, "extract", self.src, out,
                "--minzoom=%d" % self.minzoom,
                "--maxzoom=%d" % self.maxzoom] + area

    def size_gb(self, west, east, south, north):
        area = self.area_args(west, east, south, north)
        if area is None:
            return 0.0
        r = subprocess.run(self.command(os.devnull, area) + ["--dry-run"],
                           capture_output=True, text=True)
        blob = r.stdout + r.stderr
        # go-pmtiles prints humanize.Bytes: "7.4 kB", "1.2 GB". The
        # original matched "KB" only, and stopped at the first small band.
        m = re.search(r"archive size of ([\d.,]+)\s*([kmgt]?)i?b\b", blob,
                      re.I)
        if not m:
            print(blob.strip()[-500:], file=sys.stderr)
            raise SystemExit("could not parse a size from pmtiles output")
        val = float(m.group(1).replace(",", ""))
        return val * {"": 1e-9, "k": 1e-6, "m": 1e-3,
                      "g": 1.0, "t": 1e3}[m.group(2).lower()]


def plan_bands(pl, west_edge, east_edge, south, north, target):
    """original/plan-extracts.py's search, between two longitudes."""
    bands, west = [], west_edge
    while west < east_edge:
        whole = pl.size_gb(west, east_edge, south, north)
        if whole <= target:
            bands.append((west, east_edge, whole))
            break
        lo, hi, east = west, east_edge, None
        for _ in range(SEARCH_STEPS):
            mid = (lo + hi) / 2
            g = pl.size_gb(west, mid, south, north)
            print("  probe %8.2f..%8.2f  %6.2f GB" % (west, mid, g),
                  file=sys.stderr)
            if g > target:
                hi = mid
            else:
                lo, east = mid, (mid, g)
        if east is None:
            # src: original/plan-extracts.py: one degree over the target
            # (a dense city) is emitted anyway rather than looping.
            e = min(west + 1.0, east_edge)
            east = (e, pl.size_gb(west, e, south, north))
            print("  WARNING: %.2f..%.2f is %.2f GB, over target and cannot "
                  "be split further at this granularity"
                  % (west, e, east[1]), file=sys.stderr)
        bands.append((west, east[0], east[1]))
        west = east[0]
        if len(bands) > MAX_BANDS:
            raise SystemExit("too many bands - is --target too small?")
    # A band of nothing (the shape has a gap there) is no file.
    return [b for b in bands if b[2] > 0]


def data_date(pmtiles, src, today=None):
    """The date of the map data, YYYYMMDD, for the file names, as
    web/index.html's dataDate(): the OpenStreetMap replication time from
    the build's metadata, else a daily build's own name, else today."""
    try:
        r = subprocess.run([pmtiles, "show", src, "--metadata"],
                           capture_output=True, text=True, timeout=120)
        meta = json.loads(r.stdout) if r.returncode == 0 else {}
    except (OSError, ValueError, subprocess.TimeoutExpired):
        meta = {}
    t = meta.get("planetiler:osm:osmosisreplicationtime") or \
        meta.get("osm:replication_time") if isinstance(meta, dict) else None
    m = re.match(r"(\d{4})-(\d{2})-(\d{2})", t) if isinstance(t, str) else None
    if m:
        return "".join(m.groups())
    m = re.search(r"(?:^|/)(\d{8})\.pmtiles(?:$|[?#])", src)
    if m:
        return m.group(1)
    return (today or datetime.date.today()).strftime("%Y%m%d")


def slug(text):
    s = re.sub(r"[^A-Za-z0-9]+", "-", text).strip("-").lower()
    return s or "region"


def main(argv=None):
    ap = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0].strip(),
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pmtiles", default="~/pmtiles")
    ap.add_argument("--src", default=SRC_DEFAULT)
    ap.add_argument("--zoom", type=int,
                    help="the highest zoom; 14 for the map")
    ap.add_argument("--minzoom", type=int, default=None,
                    help="default --zoom. 6 brings the overview (z12) and "
                         "the status line's region and country (z6) too")
    ap.add_argument("--region", default=None,
                    help="ISO code (PT, US-OR), country or state name, or a "
                         "GeoJSON file. Default: the whole world")
    ap.add_argument("--mainland", action="store_true",
                    help="the largest part of the region and the islands "
                         "within %g degrees of it, not overseas parts"
                         % MAINLAND_NEAR)
    ap.add_argument("--list", metavar="COUNTRY",
                    help="list a country's states and their codes, and stop")
    ap.add_argument("--target", type=float, default=TARGET_DEFAULT,
                    help="GB per file, under %.2f (FAT32)" % FAT32_GB)
    ap.add_argument("--exfat", action="store_true",
                    help="one file of any size: the card is exFAT")
    ap.add_argument("--south", type=float, default=-85.0)
    ap.add_argument("--north", type=float, default=85.0)
    ap.add_argument("--prefix", default=None,
                    help="default z<zoom>_<date>_, or "
                         "<code>_z<zoom>_<date>_ for a region; the date "
                         "is the map data's")
    ap.add_argument("--ne-base", default=NE_BASE, help=argparse.SUPPRESS)
    ap.add_argument("--run", action="store_true", help="run the extracts too")
    a = ap.parse_args(argv)

    if a.list:
        list_states(a.list, a.ne_base)
        return 0
    if a.zoom is None:
        ap.error("--zoom is required")
    if not a.exfat and a.target >= FAT32_GB:
        raise SystemExit("--target must stay under the %.2f GB FAT32 limit; "
                         "--exfat for one file of any size" % FAT32_GB)
    minzoom = a.zoom if a.minzoom is None else a.minzoom
    if not 0 <= minzoom <= a.zoom:
        raise SystemExit("--minzoom must be 0..--zoom")
    pmtiles = os.path.expanduser(a.pmtiles)

    polys, label = None, "world"
    west, east, south, north = -180.0, 180.0, a.south, a.north
    if a.region:
        label, polys = find_region(a.region, a.ne_base)
        if a.mainland:
            kept = mainland(polys, MAINLAND_NEAR)
            print("# --mainland: %d of %d parts" % (len(kept), len(polys)))
            polys = kept
        b = bounds(polys)
        if b is None:
            raise SystemExit("%s has no area" % label)
        west, south, east, north = b
        print("# %s: lon %.2f..%.2f, lat %.2f..%.2f"
              % (label, west, east, south, north))

    zl = "z%d" % a.zoom if minzoom == a.zoom else "z%d-%d" % (minzoom, a.zoom)
    if a.prefix is not None:
        prefix = a.prefix
    else:
        # Dated by the data, as web/index.html names its files, so the map
        # asks the newest first (0053): us-or_z14_20261203_00.
        date = data_date(pmtiles, a.src)
        if a.region:
            # Named for the ISO code where there is one.
            m = re.search(r"\(([^()]+)\)$", label)
            prefix = "%s_%s_%s_" % (slug(m.group(1) if m else label), zl, date)
        else:
            prefix = "%s_%s_" % (zl, date)

    with tempfile.TemporaryDirectory() as tmp:
        pl = Planner(pmtiles, a.src, minzoom, a.zoom, polys, tmp)
        if a.exfat:
            bands = [(west, east, pl.size_gb(west, east, south, north))]
        else:
            bands = plan_bands(pl, west, east, south, north, a.target)

    print("\n# %s: %d files, %.1f GB total\n"
          % (zl, len(bands), sum(b[2] for b in bands)))
    cmds = []
    for i, (w, e, g) in enumerate(bands):
        stem = (prefix.rstrip("_") if len(bands) == 1
                else "%s%02d" % (prefix, i))
        # The shape each command reads is kept beside it, so the printed
        # commands can be run later as they stand.
        area = pl.area_args(w, e, south, north, stem + ".geojson")
        cmd = pl.command(stem + ".pmtiles", area)
        print("# %5.2f GB  lon %8.2f .. %8.2f" % (g, w, e))
        print(" ".join(cmd))
        cmds.append(cmd)

    if a.run:
        for c in cmds:
            print("\n>>> %s" % " ".join(c), file=sys.stderr)
            if subprocess.run(c).returncode != 0:
                raise SystemExit("extract failed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
