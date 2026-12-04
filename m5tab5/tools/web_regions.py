#!/usr/bin/env python3
"""
web_regions.py -- the country and state outlines web/index.html offers,
made when the site is published (0051).

    web_regions.py OUT [--ne DIR]

From Natural Earth's 1:10m admin-0 (countries) and admin-1 (states and
provinces), the same files plan_extracts.py reads, fetched into its
cache (~/.cache/errant-map/) unless --ne names a folder that has them.
OUT gets:

    index.json     [{"k": file key, "c": code, "n": name,
                     "a": country (states only), "ac": its ISO code,
                     "b": [w, s, e, n]}, ...]
    <key>.json     the outline, a MultiPolygon, simplified

The 40 MB of admin-1 is too much for a page to load to find one state,
so each outline is its own small file. Simplified with Douglas-Peucker
at SIMPLIFY degrees, which is far finer than a z14 tile; the page adds a
ring of tiles round what the outline touches, which covers the rest.

Natural Earth is public domain. Nothing here is committed: the Pages
workflow runs this into the site it publishes. To try the page locally,
run it into web/regions/ (git ignores it) and serve web/ over HTTP.

Standard library only.

SPDX-License-Identifier: MIT
"""
import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import plan_extracts as pe  # noqa: E402

# Chosen, not measured: 0.005 degrees is about 550 m, a quarter of a z14
# tile at the equator; the page's ring of one tile covers it.
SIMPLIFY = 0.005
# Chosen: 4 decimals is about 11 m.
DECIMALS = 4


def _dp(pts, tol):
    """Douglas-Peucker on an open polyline, iteratively."""
    keep = [False] * len(pts)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        a, b = stack.pop()
        ax, ay = pts[a]
        bx, by = pts[b]
        dx, dy = bx - ax, by - ay
        norm = (dx * dx + dy * dy) ** 0.5
        best, at = -1.0, -1
        for i in range(a + 1, b):
            px, py = pts[i]
            if norm == 0:
                d = ((px - ax) ** 2 + (py - ay) ** 2) ** 0.5
            else:
                d = abs(dy * px - dx * py + bx * ay - by * ax) / norm
            if d > best:
                best, at = d, i
        if best > tol:
            keep[at] = True
            stack += [(a, at), (at, b)]
    return [p for p, k in zip(pts, keep) if k]


def simplify_ring(ring, tol=SIMPLIFY):
    """A closed ring, simplified and rounded; a small island that would
    collapse is kept as its own box rather than lost."""
    r = lambda p: [round(p[0], DECIMALS), round(p[1], DECIMALS)]
    if len(ring) < 4:
        return None
    # split at the point farthest from the first, so both halves are open
    far = max(range(len(ring)),
              key=lambda i: (ring[i][0] - ring[0][0]) ** 2
              + (ring[i][1] - ring[0][1]) ** 2)
    if far == 0:
        return None
    out = _dp(ring[:far + 1], tol)[:-1] + _dp(ring[far:], tol)
    out = [r(p) for p in out]
    dedup = [out[0]]
    for p in out[1:]:
        if p != dedup[-1]:
            dedup.append(p)
    if len(dedup) >= 4:
        return dedup
    xs, ys = [p[0] for p in ring], [p[1] for p in ring]
    w, s, e, n = (round(min(xs), DECIMALS), round(min(ys), DECIMALS),
                  round(max(xs), DECIMALS), round(max(ys), DECIMALS))
    return [[w, s], [e, s], [e, n], [w, n], [w, s]]


def simplify(polys, tol=SIMPLIFY):
    out = []
    for poly in polys:
        outer = simplify_ring(poly[0], tol)
        if outer is None:
            continue
        holes = []
        for h in poly[1:]:
            hh = simplify_ring(h, tol)
            # a hole simplified to a box could cover land; drop small ones
            if hh is not None and len(hh) > 5:
                holes.append(hh)
        out.append([outer] + holes)
    return out


def entries(admin0, admin1):
    """(key, index row, polygons) for every country and state."""
    a2 = {}
    for f in admin0:
        a3 = pe._p(f, "ADM0_A3")
        code = pe._p(f, "ISO_A2_EH", "ISO_A2") or a3
        a2[a3] = code
        polys = pe.polygons_of(f)
        if not polys:
            continue
        yield ("c-" + a3,
               {"c": code, "n": pe._p(f, "NAME_EN", "NAME", "ADMIN")},
               polys)
    for f in admin1:
        key = pe._p(f, "adm1_code")
        polys = pe.polygons_of(f) if f.get("geometry") else []
        if not key or not polys:
            continue
        a3 = pe._p(f, "adm0_a3")
        yield ("s-" + key,
               {"c": pe._p(f, "iso_3166_2"), "n": pe._p(f, "name_en", "name"),
                "a": pe._p(f, "admin"), "ac": a2.get(a3, a3)},
               polys)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("out")
    ap.add_argument("--ne", default=pe.NE_BASE,
                    help="a folder holding the Natural Earth GeoJSON files")
    ap.add_argument("--tolerance", type=float, default=SIMPLIFY)
    a = ap.parse_args(argv)

    os.makedirs(a.out, exist_ok=True)
    index, total = [], 0
    for key, row, polys in entries(pe.natural_earth(pe.NE_ADMIN0, a.ne),
                                   pe.natural_earth(pe.NE_ADMIN1, a.ne)):
        polys = simplify(polys, a.tolerance)
        b = pe.bounds(polys)
        if b is None or not row["n"]:
            continue
        row = {"k": key, **{k: v for k, v in row.items() if v}}
        row["b"] = [round(v, 2) for v in b]
        index.append(row)
        body = json.dumps({"type": "MultiPolygon", "coordinates": polys},
                          separators=(",", ":"))
        with open(os.path.join(a.out, key + ".json"), "w") as f:
            f.write(body)
        total += len(body)
    index.sort(key=lambda r: (("a" in r), r.get("a", ""), r["n"]))
    with open(os.path.join(a.out, "index.json"), "w") as f:
        json.dump(index, f, separators=(",", ":"), ensure_ascii=False)
    print("web_regions: %d outlines, %.1f MB" % (len(index), total / 1e6),
          file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
