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

original/plan-extracts.py with a region, and gentler on the server.
Without a region it plans what that did: bands of longitude over the
whole world, each under the target size. Longitude bands because the
device picks an archive by the bounding box in its header (0005), and a
band is exactly that shape.

**One read of the index** (0055). The original found each band's edge
by binary search on `pmtiles extract --dry-run`, up to nine runs a band,
and each run read the build's directories again: for the world at z14,
gigabytes of reads before a tile was fetched. This reads the header and
root once, then only the leaf directories a wanted tile can be in,
neighbours in one request, and adds up the tiles' own sizes by column
-- what web/index.html does. The region's tiles are counted with a ring
of one tile round the outline, so a band's estimate is a little over
what `pmtiles extract --region` makes. For the whole world it is still
every leaf directory once: tell it a --region if you can.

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
metadata, else a daily build's own name, else today. The map asks the
newest file first (0053). --prefix replaces the whole prefix, date
included.

**The source** defaults to Source Cooperative's mirror of the newest
Protomaps build, not Protomaps' own bucket, which they ask not to be
hotlinked. --src takes any PMTiles URL that answers range requests, or a
local file.

Standard library only. Needs `pmtiles`
(https://github.com/protomaps/go-pmtiles) for the extracts.

SPDX-License-Identifier: MIT
"""

import argparse
import array
import bisect
import datetime
import gzip
import json
import math
import os
import re
import struct
import subprocess
import sys
import urllib.request

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fetch_worldtile as fwt  # noqa: E402  the same reader, one walk

# src: source.coop/protomaps/openstreetmap, the mirror of the newest
# Protomaps build, as web/index.html's SRC_DEFAULT: Protomaps ask that
# their own bucket not be hotlinked (README.md), and a pinned daily build
# there is deleted within weeks. --src for another, or a local file.
SRC_DEFAULT = "https://data.source.coop/protomaps/openstreetmap/v4.pmtiles"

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

# src: the PMTiles v3 specification: the header and the root directory
# fit in the first 16 KiB.
ROOT_READ = 16384
# src: web/index.html GAP and CHUNK: leaves closer than GAP are read in
# one request, and no request is longer than CHUNK.
GAP, CHUNK = 65536, 8 << 20
# src: Web Mercator's limit, atan(sinh(pi)).
MAX_LAT = 85.0511287798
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


# ---------------------------------------------------------------- the index

def lon_to_x(lon, n):
    return (lon + 180.0) / 360.0 * n


def lat_to_y(lat, n):
    r = math.radians(max(-MAX_LAT, min(MAX_LAT, lat)))
    return (1 - math.log(math.tan(r) + 1 / math.cos(r)) / math.pi) / 2 * n


def x_to_lon(x, n):
    return x / n * 360.0 - 180.0


def zoom_base(z):
    """The first tile id of zoom z: every lower zoom's tiles before it."""
    return (4 ** z - 1) // 3


def tileid_to_zxy(tid):
    """go-pmtiles IDToZxy: fetch_worldtile.zxy_to_tileid() backwards."""
    z = 0
    while zoom_base(z + 1) <= tid:
        z += 1
    t, x, y, s, n = tid - zoom_base(z), 0, 0, 1, 1 << z
    while s < n:
        rx = (t // 2) & 1
        ry = (t ^ rx) & 1
        if ry == 0:
            if rx == 1:
                x, y = s - 1 - x, s - 1 - y
            x, y = y, x
        x += s * rx
        y += s * ry
        t //= 4
        s *= 2
    return z, x, y


def _merge(spans):
    spans.sort()
    out = [list(spans[0])]
    for a, b in spans[1:]:
        if a <= out[-1][1] + 1:
            out[-1][1] = max(out[-1][1], b)
        else:
            out.append([a, b])
    return out


def cover(polys, z):
    """web/index.html cover(): the tiles at zoom z that the outline
    touches and one ring round them, as {y: [[x0, x1], ...]} inclusive.
    The ring makes the estimate an upper bound on `pmtiles extract
    --region`, which takes the tiles the outline touches."""
    n = 1 << z
    rows = {}

    def add(y, x0, x1):
        if 0 <= y < n:
            x0 = max(0, min(n - 1, int(math.floor(x0))))
            x1 = max(0, min(n - 1, int(math.floor(x1))))
            if x1 >= x0:
                rows.setdefault(y, []).append((x0, x1))

    for poly in polys:
        edges = []
        for ring in poly:
            pts = [(lon_to_x(p[0], n), lat_to_y(p[1], n)) for p in ring]
            for (x1, y1), (x2, y2) in zip(pts, pts[1:]):
                edges.append((x1, y1, x2, y2))
                ya, yb = min(y1, y2), max(y1, y2)
                if ya == yb:
                    add(int(math.floor(ya)), min(x1, x2), max(x1, x2))
                    continue
                for r in range(max(0, int(math.floor(ya))),
                               min(n - 1, int(math.floor(yb))) + 1):
                    t0 = (max(ya, r) - y1) / (y2 - y1)
                    t1 = (min(yb, r + 1) - y1) / (y2 - y1)
                    xa, xb = x1 + t0 * (x2 - x1), x1 + t1 * (x2 - x1)
                    add(r, min(xa, xb), max(xa, xb))
        if not edges:
            continue
        edges.sort(key=lambda e: min(e[1], e[3]))
        nxt, active = 0, []
        r0 = max(0, int(math.floor(min(edges[0][1], edges[0][3]))))
        y_max = max(max(e[1], e[3]) for e in edges)
        for r in range(r0, min(n - 1, int(math.floor(y_max))) + 1):
            yc = r + 0.5
            while nxt < len(edges) and min(edges[nxt][1], edges[nxt][3]) <= yc:
                active.append(edges[nxt])
                nxt += 1
            active = [e for e in active if max(e[1], e[3]) > yc]
            xs = sorted(x1 + (yc - y1) * (x2 - x1) / (y2 - y1)
                        for x1, y1, x2, y2 in active
                        if (y1 <= yc) != (y2 <= yc))
            for i in range(0, len(xs) - 1, 2):
                add(r, xs[i], xs[i + 1])
    out = {}
    for y in {y + d for y in rows for d in (-1, 0, 1)}:
        if not 0 <= y < n:
            continue
        sp = [(max(0, a - 1), min(n - 1, b + 1))
              for d in (-1, 0, 1) for a, b in rows.get(y + d, ())]
        if sp:
            out[y] = _merge(sp)
    return out


def wanted_ids(polys, minzoom, maxzoom):
    """Every tile id the region wants, minzoom..maxzoom, sorted."""
    ids = []
    for z in range(minzoom, maxzoom + 1):
        for y, spans in cover(polys, z).items():
            for a, b in spans:
                ids.extend(fwt.zxy_to_tileid(z, x, y) for x in range(a, b + 1))
    ids.sort()
    return array.array("Q", ids)


class Index:
    """A PMTiles archive's header, metadata and directories, read once:
    the header and root in one range request, leaves only where a wanted
    tile can be, neighbouring leaves in one request."""

    def __init__(self, src, source=None):
        self.src = source or (fwt.Source(path=src) if os.path.exists(src)
                              else fwt.Source(url=src))
        self.requests = 0
        self.read_bytes = 0
        first = self._read(0, ROOT_READ, short=True)
        if first[:7] != b"PMTiles" or first[7] != 3:
            raise SystemExit("%s: not a PMTiles v3 archive" % src)
        (self.root_off, self.root_len, self.meta_off, self.meta_len,
         self.leaf_off, self.leaf_len, self.data_off,
         self.data_len) = struct.unpack_from("<8Q", first, 8)
        self.clustered, self.internal = first[96], first[97]
        self.min_zoom, self.max_zoom = first[100], first[101]
        self.root = fwt.directory(self._slice(first, self.root_off,
                                              self.root_len), self.internal)
        raw = self._slice(first, self.meta_off, self.meta_len)
        try:
            self.meta = json.loads(gzip.decompress(raw) if self.internal == 2
                                   else raw) if raw else {}
        except ValueError:
            self.meta = {}

    def _read(self, off, n, short=False):
        if short and self.src.path:
            with open(self.src.path, "rb") as f:
                f.seek(off)
                b = f.read(n)
        elif short:
            try:
                b = self.src.read(off, n)
            except IOError:
                # a file under ROOT_READ answers short; ask for its header
                h = self.src.read(0, 127)
                end = max(struct.unpack_from("<Q", h, o)[0]
                          + struct.unpack_from("<Q", h, o + 8)[0]
                          for o in (8, 24))
                b = self.src.read(off, min(n, end))
        else:
            b = self.src.read(off, n)
        self.read_bytes += len(b)
        self.requests += 1
        return b

    def _slice(self, first, off, n):
        return first[off:off + n] if off + n <= len(first) else \
            self._read(off, n)

    def walk(self, wants, progress=None):
        """Every tile entry (tile id, run, offset, length) that a wanted
        tile id falls in, in tile id order. wants(lo, hi) says whether
        any wanted id is in [lo, hi)."""
        return self._walk(self.root, wants, progress, 0)

    def _walk(self, entries, wants, progress, depth):
        if depth > 3:   # src: mapcore pmt_find(): at most 4 levels
            raise SystemExit("directories nested too deep")
        leaves = []
        for i, (tid, run, off, ln) in enumerate(entries):
            if run:
                continue
            hi = entries[i + 1][0] if i + 1 < len(entries) else float("inf")
            if wants(tid, hi):
                leaves.append(i)
        # neighbouring leaves read together, as web/index.html gather()
        chunks, cur = {}, None
        for i in leaves:
            off, ln = self.leaf_off + entries[i][2], entries[i][3]
            if cur and off - (cur[0] + cur[1]) <= GAP and \
                    off + ln - cur[0] <= CHUNK:
                cur[1] = max(cur[1], off + ln - cur[0])
            else:
                cur = [off, ln]
            chunks[i] = cur
        got = {}
        want = set(leaves)
        for i, (tid, run, off, ln) in enumerate(entries):
            if run:
                yield entries[i]
                continue
            if i not in want:
                continue
            c = chunks[i]
            key = (c[0], c[1])
            if key not in got:
                got.clear()
                got[key] = self._read(c[0], c[1])
                if progress:
                    progress(self.read_bytes)
            at = self.leaf_off + off - c[0]
            sub = fwt.directory(got[key][at:at + ln], self.internal)
            yield from self._walk(sub, wants, progress, depth + 1)


def column_bytes(index, minzoom, maxzoom, polys, south, north, progress=None):
    """The bytes of the tiles to extract, by maxzoom column, from one walk
    of the index: {column: bytes}. A tile below maxzoom counts in its
    westmost column. A content shared by many tiles (the sea) counts
    once: in a clustered archive a tile's content is new only when its
    offset is past every offset seen before it."""
    lo_id, hi_id = zoom_base(minzoom), zoom_base(maxzoom + 1)
    if polys is not None:
        ids = wanted_ids(polys, minzoom, maxzoom)

        def first_wanted(lo, hi):
            k = bisect.bisect_left(ids, lo)
            return ids[k] if k < len(ids) and ids[k] < hi else None
    else:
        y_lim = {}

        def first_wanted(lo, hi):
            lo, hi = max(lo, lo_id), min(hi, hi_id)
            return lo if lo < hi else None

    def wants(lo, hi):
        return first_wanted(lo, hi) is not None

    cols, top = {}, -1
    for tid, run, off, ln in index.walk(wants, progress):
        t = first_wanted(tid, tid + run)
        if t is None:
            continue
        if index.clustered:
            if off <= top:
                continue
            top = off
        z, x, y = tileid_to_zxy(t)
        if polys is None:
            # the world's latitude limits, on the run's first tile
            n = 1 << z
            ys = y_lim.get(z)
            if ys is None:
                ys = y_lim[z] = (lat_to_y(north, n) - 1, lat_to_y(south, n))
            if not ys[0] <= y <= ys[1]:
                continue
        c = x << (maxzoom - z)
        cols[c] = cols.get(c, 0) + ln
    return cols


def plan_columns(cols, maxzoom, target):
    """Bands of whole maxzoom columns, each under target bytes where one
    column allows: [(west, east, bytes)]. Greedy, west to east."""
    n = 1 << maxzoom
    keys = sorted(cols)
    if not keys:
        return []
    bands, start, acc = [], keys[0], 0
    for c in keys:
        if target and acc and acc + cols[c] > target:
            bands.append((start, c - 1, acc))
            start, acc = c, 0
        acc += cols[c]
    bands.append((start, keys[-1], acc))
    out = []
    for i, (c0, c1, b) in enumerate(bands):
        # a band runs to where the next begins, so empty columns between
        # them (the sea) belong to one of them and nothing is left out
        west = -180.0 if i == 0 else x_to_lon(c0, n)
        east = 180.0 if i == len(bands) - 1 else x_to_lon(bands[i + 1][0], n)
        out.append((west, east, b))
    if len(out) > MAX_BANDS:
        raise SystemExit("too many bands - is --target too small?")
    return out


def area_args(polys, west, east, south, north, path):
    """--bbox for the world, --region with the outline clipped to the band
    otherwise, written to path. None when nothing of it is in the band."""
    if polys is None:
        return ["--bbox=%.4f,%s,%.4f,%s" % (west, south, east, north)]
    part = clip_lon(polys, west, east)
    if not part:
        return None
    with open(path, "w") as f:
        json.dump(as_geojson(part), f)
    return ["--region=" + path]


def data_date(meta, src, today=None):
    """The date of the map data, YYYYMMDD, for the file names, as
    web/index.html's dataDate(): the OpenStreetMap replication time from
    the build's metadata, else a daily build's own name, else today."""
    t = None
    if isinstance(meta, dict):
        t = meta.get("planetiler:osm:osmosisreplicationtime") or \
            meta.get("osm:replication_time")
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

    # One walk of the build's index sizes every band, where the original
    # asked `pmtiles extract --dry-run` up to nine times a band, each
    # reading the directories again (0055).
    index = Index(a.src)
    if index.max_zoom < a.zoom:
        raise SystemExit("%s stops at zoom %d" % (a.src, index.max_zoom))
    minzoom = max(minzoom, index.min_zoom)

    def progress(n):
        print("  index: %.1f MB read" % (n / 1e6), file=sys.stderr)

    cols = column_bytes(index, minzoom, a.zoom, polys, south, north,
                        progress)
    target = 0 if a.exfat else a.target * 1e9
    bands = plan_columns(cols, a.zoom, target)
    if not bands:
        raise SystemExit("the build has no tiles there")
    if polys is not None:
        # held to the region's own longitudes, so its header boxes are
        bands = [(max(w, west), min(e, east), g) for w, e, g in bands]
    print("# read %.1f MB of the build's index, once"
          % (index.read_bytes / 1e6), file=sys.stderr)

    if a.prefix is not None:
        prefix = a.prefix
    else:
        # Dated by the data, as web/index.html names its files, so the map
        # asks the newest first (0053): us-or_z14_20261203_00.
        date = data_date(index.meta, a.src)
        if a.region:
            # Named for the ISO code where there is one.
            m = re.search(r"\(([^()]+)\)$", label)
            prefix = "%s_%s_%s_" % (slug(m.group(1) if m else label), zl, date)
        else:
            prefix = "%s_%s_" % (zl, date)

    # src: an estimate from the tiles' own sizes; directories and the
    # header add well under a percent.
    print("\n# %s: %d files, about %.2f GB total\n"
          % (zl, len(bands), sum(b[2] for b in bands) / 1e9))
    cmds = []
    for i, (w, e, g) in enumerate(bands):
        stem = (prefix.rstrip("_") if len(bands) == 1
                else "%s%02d" % (prefix, i))
        # The shape each command reads is kept beside it, so the printed
        # commands can be run later as they stand.
        area = area_args(polys, w, e, south, north, stem + ".geojson")
        if area is None:
            continue
        cmd = [pmtiles, "extract", a.src, stem + ".pmtiles",
               "--minzoom=%d" % minzoom, "--maxzoom=%d" % a.zoom] + area
        print("# %5.2f GB  lon %8.2f .. %8.2f" % (g / 1e9, w, e))
        if g > FAT32_GB * 1e9 and not a.exfat:
            print("# WARNING: over FAT32's limit even so: one column of "
                  "this zoom is that dense; --exfat", file=sys.stderr)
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
