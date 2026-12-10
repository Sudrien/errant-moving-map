#!/usr/bin/env python3
"""
plan_extracts.py -- maps for the card as grid pieces (0075): the whole
world or one named country or state, one file per zoom-8 tile, written
here from a Protomaps build read in byte ranges.

    plan_extracts.py --region "Oregon"            # what it would make
    plan_extracts.py --region US-OR --run         # make it
    plan_extracts.py --region my-area.geojson --run --out /media/card/maps
    plan_extracts.py --around 45.52,-122.68 --send /dev/ttyACM0  # onto a Tab5
    plan_extracts.py --around 45.52,-122.68 --run # the 4 pieces nearest
    plan_extracts.py --run                        # the world, a column at a time
    plan_extracts.py --list "United States"

**Pieces** (m5tab5/main/mapgrid.h): each zoom-8 tile the region's
zoom-14 cover touches becomes 8/<x>/8-<x>-<y>_12-14_<date>.pmtiles,
holding every zoom-12 and zoom-14 tile under it -- what the map reads --
for the whole tile, so a piece is the same file whatever region brought
it. The folder per column is for FAT32, whose folders take some 16,000
names this long; the world is 65,536 pieces. Region and country names,
zoom 6, go into one file for the region at the top: us-or_6_<date>.pmtiles
(world_6_<date> for the world). The same pieces as the maps page and the
CardputerZero make.

**Written here**, not by `pmtiles extract`, which takes a run of zooms
and so cannot leave 13 out. The build's header and root are read once,
then only the leaf directories a wanted tile can be in, neighbours in
one request, then the tiles, neighbours in one request. The world goes
a column of pieces at a time, so memory stays some tens of MB.

**--around LAT,LON** makes the 2 x 2 pieces whose middle is nearest the
place, so it sits in the middle of them, never near an edge: what the
CardputerZero and the maps page call around here.

**--send PORT** makes the files (here, or in --out) and then puts them
on a Tab5's card in maps/ over the USB-C cable, as the maps page's "Send
to the Tab5" does (tab5_send.py; needs pyserial and the map's own .bin
running). A file already on the card to the byte is not sent again.

**Resume**: each file is written through <name>.part and renamed when
whole; a file already there at exactly its size is kept and nothing
fetched for it, so running the same command again carries on.

**--region** takes an ISO code (PT, US-OR, CA-BC), a country or state
name, or a GeoJSON file of your own. Names and codes come from Natural
Earth's 1:10m admin-0 (countries) and admin-1 (states and provinces),
public domain, downloaded once into ~/.cache/errant-map/.

**Dates** are the map data's, as the maps page's: the OpenStreetMap date
in the build's metadata, else a daily build's own name, else today. Of
two dates of one piece the map uses the newer.

**The source** defaults to Source Cooperative's mirror of the newest
Protomaps build, not Protomaps' own bucket, which they ask not to be
hotlinked. --src takes any PMTiles URL that answers range requests, or a
local file.

Standard library only, but for --send, which needs pyserial.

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

# What the map reads (README, Maps): 14 the map, 12 the overview and
# towns, 6 region names; 12 and 14 in a piece per zoom-8 tile.
NAME_ZOOM, OVERVIEW_ZOOM, MAP_ZOOM, GRID_ZOOM = 6, 12, 14, 8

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
# src: the PMTiles v3 specification: 127 header bytes, and a root
# directory that with them fits in the first 16 KiB.
HEADER_LEN = 127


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
        self.tile_comp, self.tile_type = first[98], first[99]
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


# ---------------------------------------------------------------- pieces

def grid_cells(polys, south=-MAX_LAT, north=MAX_LAT):
    """The zoom-8 tiles to make, {x: [y, ...]} sorted: those the outline's
    zoom-14 cover touches, or with no outline every one between the
    latitudes."""
    d = MAP_ZOOM - GRID_ZOOM
    cells = {}
    if polys is None:
        n = 1 << GRID_ZOOM
        y0 = max(0, int(lat_to_y(north, n)))
        y1 = min(n - 1, int(lat_to_y(south, n)))
        return {x: list(range(y0, y1 + 1)) for x in range(n)}
    for y, spans in cover(polys, MAP_ZOOM).items():
        for a, b in spans:
            for x in range(a >> d, (b >> d) + 1):
                cells.setdefault(x, set()).add(y >> d)
    return {x: sorted(ys) for x, ys in sorted(cells.items())}


def around_cells(lat, lon):
    """The 2 x 2 zoom-8 tiles whose middle is nearest lat, lon, {x: [y]}."""
    n = 1 << GRID_ZOOM
    x0 = int(math.floor(lon_to_x(lon, n) - 0.5))
    y0 = max(0, min(n - 2, int(math.floor(lat_to_y(lat, n) - 0.5))))
    cells = {}
    for dx in (0, 1):
        cells.setdefault((x0 + dx) % n, []).extend((y0, y0 + 1))
    return dict(sorted(cells.items()))


def piece_name(x, y, date):
    return "%d-%d-%d_%d-%d_%s.pmtiles" % (GRID_ZOOM, x, y, OVERVIEW_ZOOM,
                                          MAP_ZOOM, date)


def piece_dir(x):
    return os.path.join(str(GRID_ZOOM), str(x))


def piece_ids(x, y):
    """Every zoom-12 and zoom-14 tile id under zoom-8 tile x, y, sorted."""
    ids = []
    for z in (OVERVIEW_ZOOM, MAP_ZOOM):
        k = 1 << (z - GRID_ZOOM)
        ids.extend(fwt.zxy_to_tileid(z, xx, yy)
                   for yy in range(y * k, y * k + k)
                   for xx in range(x * k, x * k + k))
    ids.sort()
    return ids


def collect(index, ids, progress=None):
    """The tiles of `ids` (sorted) the build has: [(tile id, offset,
    length)] in id order, offsets relative to its tile data."""
    ids = array.array("Q", ids)

    def wants(lo, hi):
        k = bisect.bisect_left(ids, lo)
        return k < len(ids) and ids[k] < hi

    out = []
    for tid, run, off, ln in index.walk(wants, progress):
        k = bisect.bisect_left(ids, tid)
        while k < len(ids) and ids[k] < tid + run:
            out.append((ids[k], off, ln))
            k += 1
    return out


def _varint(out, v):
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)


def serialize_dir(entries):
    """The specification's directory, gzipped: (tile id, run, offset,
    length) in id order."""
    b = bytearray()
    _varint(b, len(entries))
    last = 0
    for tid, _, _, _ in entries:
        _varint(b, tid - last)
        last = tid
    for e in entries:
        _varint(b, e[1])
    for e in entries:
        _varint(b, e[3])
    for i, e in enumerate(entries):
        prev = entries[i - 1] if i else None
        _varint(b, 0 if prev and e[2] == prev[2] + prev[3] else e[2] + 1)
    return gzip.compress(bytes(b), mtime=0)


def layout(tiles):
    """Where everything goes: (entries, contents) -- directory entries
    with runs, new offsets in id order (clustered), and the contents
    [(source offset, length, new offset)] each once."""
    new_off, contents, entries, at = {}, [], [], 0
    for tid, off, ln in tiles:
        if off not in new_off:
            new_off[off] = at
            contents.append((off, ln, at))
            at += ln
        o = new_off[off]
        if entries and entries[-1][2] == o and \
                entries[-1][0] + entries[-1][1] == tid:
            t, r, oo, ll = entries[-1]
            entries[-1] = (t, r + 1, oo, ll)
        else:
            entries.append((tid, 1, o, ln))
    return entries, contents


def directories(entries):
    """(root, leaves) gzipped: one root if it fits beside the header in
    the first 16 KiB, else leaves of a size that lets the root fit."""
    root = serialize_dir(entries)
    if HEADER_LEN + len(root) <= ROOT_READ:
        return root, b""
    per = 4096
    while True:
        leaves, rents = bytearray(), []
        for i in range(0, len(entries), per):
            chunk = serialize_dir(entries[i:i + per])
            rents.append((entries[i][0], 0, len(leaves), len(chunk)))
            leaves += chunk
        root = serialize_dir(rents)
        if HEADER_LEN + len(root) <= ROOT_READ:
            return root, bytes(leaves)
        per *= 2


def write_header(h):
    b = bytearray(HEADER_LEN)
    b[0:7] = b"PMTiles"
    b[7] = 3
    struct.pack_into("<11Q", b, 8, h["root_off"], h["root_len"],
                     h["meta_off"], h["meta_len"], h["leaf_off"],
                     h["leaf_len"], h["data_off"], h["data_len"],
                     h["addressed"], h["entries"], h["contents"])
    b[96], b[97], b[98], b[99] = 1, 2, h["tile_comp"], h["tile_type"]
    b[100], b[101] = h["min_zoom"], h["max_zoom"]
    w, s, e, n = h["bounds"]
    struct.pack_into("<4i", b, 102, *(int(round(v * 1e7)) for v in (w, s, e, n)))
    b[118] = h["center_zoom"]
    struct.pack_into("<2i", b, 119, int(round((w + e) / 2 * 1e7)),
                     int(round((s + n) / 2 * 1e7)))
    return bytes(b)


def write_archive(index, tiles, path, min_zoom, max_zoom, bounds, extra,
                  progress=None):
    """tiles (from collect()) into a PMTiles archive at path, through
    path.part. A file already at path at exactly this size is kept and
    nothing fetched: True if so."""
    entries, contents = layout(tiles)
    root, leaves = directories(entries)
    meta = dict(index.meta) if isinstance(index.meta, dict) else {}
    meta.update(extra)
    meta = gzip.compress(json.dumps(meta, sort_keys=True).encode(), mtime=0)
    data_len = sum(c[1] for c in contents)
    h = dict(root_off=HEADER_LEN, root_len=len(root))
    h.update(meta_off=HEADER_LEN + len(root), meta_len=len(meta))
    h.update(leaf_off=h["meta_off"] + len(meta), leaf_len=len(leaves))
    h.update(data_off=h["leaf_off"] + len(leaves), data_len=data_len,
             addressed=len(tiles), entries=len(entries),
             contents=len(contents), tile_comp=index.tile_comp,
             tile_type=index.tile_type, min_zoom=min_zoom, max_zoom=max_zoom,
             bounds=bounds, center_zoom=max_zoom)
    size = h["data_off"] + data_len
    if os.path.exists(path) and os.path.getsize(path) == size:
        return True
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    part = path + ".part"
    with open(part, "wb") as f:
        f.write(write_header(h) + root + meta + leaves)
        # the tiles in output order, read in source order, neighbours in
        # one request (GAP, CHUNK)
        by_src = sorted(contents)
        got = {}
        i = 0
        while i < len(by_src):
            start = by_src[i][0]
            j, end = i, by_src[i][0] + by_src[i][1]
            while j + 1 < len(by_src) and by_src[j + 1][0] - end <= GAP and \
                    by_src[j + 1][0] + by_src[j + 1][1] - start <= CHUNK:
                j += 1
                end = max(end, by_src[j][0] + by_src[j][1])
            blob = index._read(index.data_off + start, end - start)
            for off, ln, _ in by_src[i:j + 1]:
                got[off] = blob[off - start:off - start + ln]
            i = j + 1
            if progress:
                progress(index.read_bytes)
        for off, _, _ in contents:
            f.write(got[off])
    os.replace(part, path)
    return False


def cell_bounds(x, y):
    n = 1 << GRID_ZOOM
    return (x_to_lon(x, n), y_to_lat(y + 1, n), x_to_lon(x + 1, n),
            y_to_lat(y, n))


def y_to_lat(y, n):
    return math.degrees(math.atan(math.sinh(math.pi * (1 - 2 * y / n))))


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
    ap.add_argument("--src", default=SRC_DEFAULT)
    ap.add_argument("--region", default=None,
                    help="ISO code (PT, US-OR), country or state name, or a "
                         "GeoJSON file. Default: the whole world")
    ap.add_argument("--around", metavar="LAT,LON",
                    help="the four pieces nearest a place, instead of a region")
    ap.add_argument("--mainland", action="store_true",
                    help="the largest part of the region and the islands "
                         "within %g degrees of it, not overseas parts"
                         % MAINLAND_NEAR)
    ap.add_argument("--list", metavar="COUNTRY",
                    help="list a country's states and their codes, and stop")
    ap.add_argument("--south", type=float, default=-MAX_LAT)
    ap.add_argument("--north", type=float, default=MAX_LAT)
    ap.add_argument("--out", default=".",
                    help="the card's maps/ folder, or the CardputerZero's "
                         "~/maps: the names file there, pieces in 8/<x>/")
    ap.add_argument("--ne-base", default=NE_BASE, help=argparse.SUPPRESS)
    ap.add_argument("--run", action="store_true",
                    help="write the files; without it, only say what they "
                         "would be")
    ap.add_argument("--send", metavar="PORT",
                    help="write the files, then send them to a Tab5's card "
                         "(maps/) over USB: /dev/ttyACM0, COM5, ... "
                         "Needs pyserial")
    a = ap.parse_args(argv)
    if a.send:
        a.run = True

    if a.list:
        list_states(a.list, a.ne_base)
        return 0

    polys, label, stem, cells = None, "world", "world", None
    if a.around:
        try:
            lat, lon = (float(v) for v in a.around.split(","))
        except ValueError:
            raise SystemExit("--around takes LAT,LON")
        if not (-85 <= lat <= 85 and -180 <= lon <= 180):
            raise SystemExit("--around: %r is not a place" % a.around)
        cells = around_cells(lat, lon)
        n = 1 << GRID_ZOOM
        xs = list(cells)
        ys = cells[xs[0]]
        # the names file's area: the cells' box (the west one first,
        # even across the antimeridian)
        w, e = x_to_lon(min(xs), n), x_to_lon(max(xs) + 1, n)
        polys = [[[[w, y_to_lat(ys[1] + 1, n)], [e, y_to_lat(ys[1] + 1, n)],
                   [e, y_to_lat(ys[0], n)], [w, y_to_lat(ys[0], n)],
                   [w, y_to_lat(ys[1] + 1, n)]]]]
        label = "Around %.4f, %.4f" % (lat, lon)
        stem = slug("around_%.3f_%.3f" % (lat, lon))    # as the page's and the CardputerZero's
    elif a.region:
        label, polys = find_region(a.region, a.ne_base)
        if a.mainland:
            kept = mainland(polys, MAINLAND_NEAR)
            print("# --mainland: %d of %d parts" % (len(kept), len(polys)))
            polys = kept
        b = bounds(polys)
        if b is None:
            raise SystemExit("%s has no area" % label)
        print("# %s: lon %.2f..%.2f, lat %.2f..%.2f" % ((label,) + (b[0], b[2], b[1], b[3])))
        # named for the ISO code where there is one
        m = re.search(r"\(([^()]+)\)$", label)
        stem = slug(m.group(1) if m else label)

    index = Index(a.src)
    if index.max_zoom < MAP_ZOOM:
        raise SystemExit("%s stops at zoom %d; the map needs %d"
                         % (a.src, index.max_zoom, MAP_ZOOM))
    date = data_date(index.meta, a.src)
    if cells is None:
        cells = grid_cells(polys, a.south, a.north)
    count = sum(len(ys) for ys in cells.values())
    print("# %d pieces in %d column folders, dated %s" % (count, len(cells), date))
    # No time made, and in a piece no region: the same piece is then the
    # same bytes whichever run or region made it, and a second run's size
    # check keeps it (write_archive). The names file says its region.
    extra = {"errant:extract": {"region": label, "source": a.src}}
    piece_extra = {"errant:extract": {"source": a.src}}

    def progress(n):
        print("\r  %.1f MB read" % (n / 1e6), end="", file=sys.stderr)

    total, kept, made = 0, 0, 0
    written = []        # paths under a.out, for --send
    # region and country names: one file for the area, zoom 6
    if index.min_zoom <= NAME_ZOOM:
        if polys is None:
            n = 1 << NAME_ZOOM
            ids = sorted(fwt.zxy_to_tileid(NAME_ZOOM, x, y) for x in range(n) for y in range(n))
            box = (-180.0, a.south, 180.0, a.north)
        else:
            ids = list(wanted_ids(polys, NAME_ZOOM, NAME_ZOOM))
            box = bounds(polys)
        tiles = collect(index, ids)
        name = "%s_%d_%s.pmtiles" % (stem, NAME_ZOOM, date)
        size = sum(t[2] for t in tiles)
        total += size
        print("%s  %d tiles, %.1f MB" % (name, len(tiles), size / 1e6))
        if a.run and tiles:
            skipped = write_archive(index, tiles, os.path.join(a.out, name), NAME_ZOOM, NAME_ZOOM, box, extra)
            written.append(name)
            kept += skipped
            made += not skipped

    # the pieces, a column at a time
    for x, ys in cells.items():
        ids = []
        for y in ys:
            ids.extend(piece_ids(x, y))
        ids.sort()
        tiles = collect(index, ids, progress if a.run else None)
        by_cell = {}
        for t in tiles:
            z, tx, ty = tileid_to_zxy(t[0])
            by_cell.setdefault(ty >> (z - GRID_ZOOM), []).append(t)
        for y in sorted(by_cell):
            name = piece_name(x, y, date)
            size = sum(t[2] for t in by_cell[y])
            total += size
            print("%s  %d tiles, %.1f MB" % (os.path.join(piece_dir(x), name), len(by_cell[y]), size / 1e6))
            if a.run:
                skipped = write_archive(index, by_cell[y], os.path.join(a.out, piece_dir(x), name),
                                        OVERVIEW_ZOOM, MAP_ZOOM, cell_bounds(x, y), piece_extra)
                written.append(os.path.join(piece_dir(x), name))
                kept += skipped
                made += not skipped
    # src: the tiles' own sizes; a shared tile counted each time, so an
    # upper bound; directories add well under a percent.
    print("# about %.2f GB at most" % (total / 1e9))
    if a.run:
        print("\n# %d written, %d already there, into %s" % (made, kept, a.out))
        if a.send and written:
            import tab5_send
            print("# to the Tab5 on %s" % a.send)
            tab5_send.send(a.send, written, a.out)
    else:
        print("# --run to write them")
    return 0


if __name__ == "__main__":
    sys.exit(main())
