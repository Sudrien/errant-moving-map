/*
 * pmtiles_extract.cpp -- see pmtiles_extract.h. Each function says which
 * of web/index.html's it is; the comments there are the long version.
 *
 * SPDX-License-Identifier: MIT
 */
#include "pmtiles_extract.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <set>
#include <unordered_set>

#include <zlib.h>

namespace errant::extract {
namespace {

// src: web/index.html GAP and CHUNK: ranges closer than this are read in
// one request (the gap fetched and dropped), and no request is longer
// than CHUNK. The page runs PARALLEL 4; this runs one at a time, on a
// worker thread.
constexpr uint64_t kGap = 65536;
constexpr uint64_t kChunk = 8u << 20;
// src: web/index.html MAX_LAT, Web Mercator's limit, atan(sinh(pi)).
constexpr double kMaxLat = 85.0511287798;
constexpr double kPi = 3.14159265358979323846;

const std::string kCancelled = "cancelled";

uint64_t u64(const uint8_t* b) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = v << 8 | b[i];
    return v;
}

int32_t i32(const uint8_t* b) {
    return static_cast<int32_t>(static_cast<uint32_t>(b[0]) | static_cast<uint32_t>(b[1]) << 8 |
                                static_cast<uint32_t>(b[2]) << 16 | static_cast<uint32_t>(b[3]) << 24);
}

void put64(uint8_t* b, uint64_t v) {
    for (int i = 0; i < 8; ++i) b[i] = static_cast<uint8_t>(v >> (8 * i));
}

void put32(uint8_t* b, int32_t v) {
    const auto u = static_cast<uint32_t>(v);
    for (int i = 0; i < 4; ++i) b[i] = static_cast<uint8_t>(u >> (8 * i));
}

int32_t e7(double v) {
    return static_cast<int32_t>(std::lround(v * 1e7));
}

void varint(std::vector<uint8_t>& out, uint64_t v) {
    while (v >= 128) {
        out.push_back(static_cast<uint8_t>((v & 127) | 128));
        v >>= 7;
    }
    out.push_back(static_cast<uint8_t>(v));
}

bool read_varint(const std::vector<uint8_t>& b, size_t& p, uint64_t& v) {
    v = 0;
    int shift = 0;
    for (;;) {
        if (p >= b.size() || shift > 63) return false;
        const uint8_t c = b[p++];
        v |= static_cast<uint64_t>(c & 0x7f) << shift;
        shift += 7;
        if (!(c & 0x80)) return true;
    }
}

bool decompress(const std::vector<uint8_t>& in, uint8_t codec, std::vector<uint8_t>& out,
                std::string& err) {
    if (codec == kCompressNone) {
        out = in;
        return true;
    }
    if (codec == kCompressGzip) {
        if (gunzip(in, out)) return true;
        err = "a directory did not decompress";
        return false;
    }
    err = "this archive uses compression " + std::to_string(codec) + "; only gzip and none are read";
    return false;
}

// Ranges, sorted by offset, gathered into requests (the page's gather()).
struct Request {
    uint64_t off, len;
    std::vector<size_t> items;
};

std::vector<Request> gather(const std::vector<uint64_t>& offs, const std::vector<uint64_t>& lens,
                            const std::vector<size_t>& order) {
    std::vector<Request> out;
    for (size_t i : order) {
        const uint64_t o = offs[i], l = lens[i];
        if (!out.empty()) {
            Request& cur = out.back();
            if (o >= cur.off && o - (cur.off + cur.len) <= kGap && o + l - cur.off <= kChunk) {
                cur.len = std::max(cur.len, o + l - cur.off);
                cur.items.push_back(i);
                continue;
            }
            /* o < cur.off + cur.len (a shared tile) also lands here when
             * it is inside: o - (end) wraps, so test it on its own. */
            if (o >= cur.off && o + l <= cur.off + cur.len) {
                cur.items.push_back(i);
                continue;
            }
        }
        out.push_back(Request{o, l, {i}});
    }
    return out;
}

void merge_spans(std::vector<std::pair<uint32_t, uint32_t>>& sp) {
    if (sp.size() < 2) return;
    std::sort(sp.begin(), sp.end());
    std::vector<std::pair<uint32_t, uint32_t>> out{sp[0]};
    for (size_t i = 1; i < sp.size(); ++i) {
        auto& l = out.back();
        if (sp[i].first <= static_cast<uint64_t>(l.second) + 1) {
            l.second = std::max(l.second, sp[i].second);
        } else {
            out.push_back(sp[i]);
        }
    }
    sp.swap(out);
}

double ring_area(const Ring& r) {
    double a = 0;
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
        a += r[j].first * r[i].second - r[i].first * r[j].second;
    return std::fabs(a) / 2;
}

} // namespace

// ---- header (the page's parseHeader, writeHeader)

bool parse_header(const uint8_t* b, size_t n, Header& h, std::string& err) {
    if (n < kHeaderLen) {
        err = "too short to be a PMTiles archive";
        return false;
    }
    if (std::memcmp(b, "PMTiles", 7) != 0) {
        err = "not a PMTiles archive";
        return false;
    }
    if (b[7] != 3) {
        err = "PMTiles version " + std::to_string(b[7]) + "; only version 3 is read";
        return false;
    }
    h.root_off = u64(b + 8);
    h.root_len = u64(b + 16);
    h.meta_off = u64(b + 24);
    h.meta_len = u64(b + 32);
    h.leaf_off = u64(b + 40);
    h.leaf_len = u64(b + 48);
    h.data_off = u64(b + 56);
    h.data_len = u64(b + 64);
    h.addressed = u64(b + 72);
    h.entries = u64(b + 80);
    h.contents = u64(b + 88);
    h.clustered = b[96];
    h.internal = b[97];
    h.tile_comp = b[98];
    h.tile_type = b[99];
    h.min_zoom = b[100];
    h.max_zoom = b[101];
    h.min_lon = i32(b + 102) / 1e7;
    h.min_lat = i32(b + 106) / 1e7;
    h.max_lon = i32(b + 110) / 1e7;
    h.max_lat = i32(b + 114) / 1e7;
    h.center_zoom = b[118];
    h.center_lon = i32(b + 119) / 1e7;
    h.center_lat = i32(b + 123) / 1e7;
    return true;
}

std::vector<uint8_t> write_header(const Header& h) {
    std::vector<uint8_t> b(kHeaderLen, 0);
    std::memcpy(b.data(), "PMTiles", 7);
    b[7] = 3;
    put64(&b[8], h.root_off);
    put64(&b[16], h.root_len);
    put64(&b[24], h.meta_off);
    put64(&b[32], h.meta_len);
    put64(&b[40], h.leaf_off);
    put64(&b[48], h.leaf_len);
    put64(&b[56], h.data_off);
    put64(&b[64], h.data_len);
    put64(&b[72], h.addressed);
    put64(&b[80], h.entries);
    put64(&b[88], h.contents);
    b[96] = h.clustered;
    b[97] = h.internal;
    b[98] = h.tile_comp;
    b[99] = h.tile_type;
    b[100] = h.min_zoom;
    b[101] = h.max_zoom;
    put32(&b[102], e7(h.min_lon));
    put32(&b[106], e7(h.min_lat));
    put32(&b[110], e7(h.max_lon));
    put32(&b[114], e7(h.max_lat));
    b[118] = h.center_zoom;
    put32(&b[119], e7(h.center_lon));
    put32(&b[123], e7(h.center_lat));
    return b;
}

// ---- directories (parseDir, serializeDir)

bool parse_dir(const std::vector<uint8_t>& u8, Dir& d, std::string& err) {
    size_t p = 0;
    uint64_t n = 0;
    if (!read_varint(u8, p, n) || n > u8.size()) {
        err = "directory ends inside a number";
        return false;
    }
    d.ids.assign(n, 0);
    d.runs.assign(n, 0);
    d.lens.assign(n, 0);
    d.offs.assign(n, 0);
    uint64_t last = 0, v = 0;
    bool ok = true;
    for (uint64_t i = 0; i < n && ok; ++i) { ok = read_varint(u8, p, v); last += v; d.ids[i] = last; }
    for (uint64_t i = 0; i < n && ok; ++i) ok = read_varint(u8, p, d.runs[i]);
    for (uint64_t i = 0; i < n && ok; ++i) ok = read_varint(u8, p, d.lens[i]);
    for (uint64_t i = 0; i < n && ok; ++i) {
        ok = read_varint(u8, p, v);
        d.offs[i] = (v == 0 && i > 0) ? d.offs[i - 1] + d.lens[i - 1] : v - 1;
    }
    if (!ok) err = "directory ends inside a number";
    return ok;
}

std::vector<uint8_t> serialize_dir(const Dir& d, size_t a, size_t b) {
    std::vector<uint8_t> out;
    out.reserve(16 + (b - a) * 6);
    varint(out, b - a);
    uint64_t last = 0;
    for (size_t i = a; i < b; ++i) { varint(out, d.ids[i] - last); last = d.ids[i]; }
    for (size_t i = a; i < b; ++i) varint(out, d.runs[i]);
    for (size_t i = a; i < b; ++i) varint(out, d.lens[i]);
    for (size_t i = a; i < b; ++i) {
        if (i > a && d.offs[i] == d.offs[i - 1] + d.lens[i - 1]) varint(out, 0);
        else varint(out, d.offs[i] + 1);
    }
    return out;
}

bool gzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    z_stream s{};
    if (deflateInit2(&s, Z_BEST_COMPRESSION, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) return false;
    out.assign(deflateBound(&s, static_cast<uLong>(in.size())) + 32, 0);
    s.next_in = const_cast<Bytef*>(in.data());
    s.avail_in = static_cast<uInt>(in.size());
    s.next_out = out.data();
    s.avail_out = static_cast<uInt>(out.size());
    const int r = deflate(&s, Z_FINISH);
    out.resize(s.total_out);
    deflateEnd(&s);
    return r == Z_STREAM_END;
}

bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    z_stream s{};
    if (inflateInit2(&s, 15 + 32) != Z_OK) return false;
    out.clear();
    s.next_in = const_cast<Bytef*>(in.data());
    s.avail_in = static_cast<uInt>(in.size());
    uint8_t buf[65536];
    int r;
    do {
        s.next_out = buf;
        s.avail_out = sizeof(buf);
        r = inflate(&s, Z_NO_FLUSH);
        if (r != Z_OK && r != Z_STREAM_END) break;
        out.insert(out.end(), buf, buf + (sizeof(buf) - s.avail_out));
    } while (r != Z_STREAM_END);
    inflateEnd(&s);
    return r == Z_STREAM_END;
}

// The root alone if it fits the first 16 KiB, else leaves, grown by 1.2
// until the root of leaf pointers fits (buildDirs, after go-pmtiles
// optimizeDirectories).
static bool build_dirs(const Dir& d, std::vector<uint8_t>& root, std::vector<uint8_t>& leaves) {
    const size_t n = d.ids.size(), room = kRootMax - kHeaderLen;
    if (!gzip(serialize_dir(d, 0, n), root)) return false;
    leaves.clear();
    if (root.size() <= room) return true;
    double leaf_size = std::max(4096.0, n / 3500.0);
    for (;;) {
        const size_t size = static_cast<size_t>(leaf_size);
        Dir r;
        leaves.clear();
        for (size_t i = 0; i < n; i += size) {
            std::vector<uint8_t> leaf;
            if (!gzip(serialize_dir(d, i, std::min(n, i + size)), leaf)) return false;
            r.ids.push_back(d.ids[i]);
            r.runs.push_back(0);
            r.lens.push_back(leaf.size());
            r.offs.push_back(leaves.size());
            leaves.insert(leaves.end(), leaf.begin(), leaf.end());
        }
        if (!gzip(serialize_dir(r, 0, r.ids.size()), root)) return false;
        if (root.size() <= room) return true;
        leaf_size *= 1.2;
    }
}

// ---- tile ids (zxyToId, idToZxy)

uint64_t zxy_to_id(int z, uint32_t x, uint32_t y) {
    uint64_t acc = ((uint64_t{1} << (2 * z)) - 1) / 3;
    for (int a = z - 1; a >= 0; --a) {
        const uint64_t s = uint64_t{1} << a;
        const uint64_t rx = (x & s) ? 1 : 0, ry = (y & s) ? 1 : 0;
        acc += ((3 * rx) ^ ry) * s * s;
        x &= static_cast<uint32_t>(s - 1);
        y &= static_cast<uint32_t>(s - 1);
        if (!ry) {
            if (rx) {
                x = static_cast<uint32_t>(s - 1 - x);
                y = static_cast<uint32_t>(s - 1 - y);
            }
            std::swap(x, y);
        }
    }
    return acc;
}

void id_to_zxy(uint64_t id, int& z, uint32_t& x, uint32_t& y) {
    uint64_t acc = 0;
    z = 0;
    while (acc + (uint64_t{1} << (2 * z)) <= id) {
        acc += uint64_t{1} << (2 * z);
        ++z;
    }
    uint64_t t = id - acc;
    uint64_t xx = 0, yy = 0;
    const uint64_t n = uint64_t{1} << z;
    for (uint64_t s = 1; s < n; s *= 2) {
        const uint64_t rx = (t / 2) & 1, ry = (t & 1) ^ rx;
        if (!ry) {
            if (rx) {
                xx = s - 1 - xx;
                yy = s - 1 - yy;
            }
            std::swap(xx, yy);
        }
        xx += s * rx;
        yy += s * ry;
        t /= 4;
    }
    x = static_cast<uint32_t>(xx);
    y = static_cast<uint32_t>(yy);
}

// ---- geography

double lon_to_x(double lon, double n) { return (lon + 180) / 360 * n; }

double lat_to_y(double lat, double n) {
    const double r = std::max(-kMaxLat, std::min(kMaxLat, lat)) * kPi / 180;
    return (1 - std::log(std::tan(r) + 1 / std::cos(r)) / kPi) / 2 * n;
}

double x_to_lon(double x, double n) { return x / n * 360 - 180; }

double y_to_lat(double y, double n) { return std::atan(std::sinh(kPi * (1 - 2 * y / n))) * 180 / kPi; }

Polygons box_polygon(double w, double s, double e, double n) {
    return {{{{w, s}, {e, s}, {e, n}, {w, n}, {w, s}}}};
}

bool bounds_of(const Polygons& polys, double b[4]) {
    b[0] = b[1] = INFINITY;
    b[2] = b[3] = -INFINITY;
    for (const auto& poly : polys)
        for (const auto& ring : poly)
            for (const auto& [x, y] : ring) {
                b[0] = std::min(b[0], x);
                b[2] = std::max(b[2], x);
                b[1] = std::min(b[1], y);
                b[3] = std::max(b[3], y);
            }
    return b[0] != INFINITY;
}

Polygons mainland(const Polygons& polys, double near) {
    if (polys.empty()) return polys;
    const Polygon* big = &polys[0];
    for (const auto& p : polys)
        if (!p.empty() && ring_area(p[0]) > ring_area((*big)[0])) big = &p;
    double bb[4];
    bounds_of(Polygons{*big}, bb);
    Polygons out;
    for (const auto& p : polys) {
        double pb[4];
        if (!bounds_of(Polygons{p}, pb)) continue;
        if (pb[2] >= bb[0] - near && pb[0] <= bb[2] + near && pb[3] >= bb[1] - near && pb[1] <= bb[3] + near)
            out.push_back(p);
    }
    return out;
}

// The page's cover(): every tile an edge passes through, the inside by
// even-odd at each row's middle, then one ring round the lot.
std::vector<Row> cover(const Polygons& polys, int z) {
    const double n = std::ldexp(1.0, z);
    const int64_t ni = int64_t{1} << z;
    auto clamp_x = [&](double v) { return static_cast<int64_t>(std::max(0.0, std::min(n - 1, v))); };
    std::map<int64_t, std::vector<std::pair<uint32_t, uint32_t>>> rows;
    auto add = [&](int64_t y, double x0, double x1) {
        if (y < 0 || y >= ni) return;
        const int64_t a = clamp_x(std::floor(x0)), b = clamp_x(std::floor(x1));
        if (b < a) return;
        rows[y].push_back({static_cast<uint32_t>(a), static_cast<uint32_t>(b)});
    };
    struct Edge { double x1, y1, x2, y2; };
    for (const auto& poly : polys) {
        std::vector<Edge> edges;
        for (const auto& ring : poly) {
            for (size_t i = 0; i + 1 < ring.size(); ++i) {
                const double x1 = lon_to_x(ring[i].first, n), y1 = lat_to_y(ring[i].second, n);
                const double x2 = lon_to_x(ring[i + 1].first, n), y2 = lat_to_y(ring[i + 1].second, n);
                edges.push_back({x1, y1, x2, y2});
                const double ya = std::min(y1, y2), yb = std::max(y1, y2);
                if (ya == yb) {
                    add(static_cast<int64_t>(std::floor(ya)), std::min(x1, x2), std::max(x1, x2));
                    continue;
                }
                const int64_t r0 = std::max<int64_t>(0, static_cast<int64_t>(std::floor(ya)));
                const int64_t r1 = std::min<int64_t>(ni - 1, static_cast<int64_t>(std::floor(yb)));
                for (int64_t r = r0; r <= r1; ++r) {
                    const double t0 = (std::max(ya, static_cast<double>(r)) - y1) / (y2 - y1);
                    const double t1 = (std::min(yb, static_cast<double>(r + 1)) - y1) / (y2 - y1);
                    const double xa = x1 + t0 * (x2 - x1), xb = x1 + t1 * (x2 - x1);
                    add(r, std::min(xa, xb), std::max(xa, xb));
                }
            }
        }
        if (edges.empty()) continue;
        std::sort(edges.begin(), edges.end(),
                  [](const Edge& a, const Edge& b) { return std::min(a.y1, a.y2) < std::min(b.y1, b.y2); });
        size_t next = 0;
        std::vector<Edge> active;
        const int64_t r0 = std::max<int64_t>(0, static_cast<int64_t>(std::floor(std::min(edges[0].y1, edges[0].y2))));
        double y_max = -INFINITY;
        for (const auto& e : edges) y_max = std::max({y_max, e.y1, e.y2});
        const int64_t r_end = std::min<int64_t>(ni - 1, static_cast<int64_t>(std::floor(y_max)));
        for (int64_t r = r0; r <= r_end; ++r) {
            const double yc = r + 0.5;
            while (next < edges.size() && std::min(edges[next].y1, edges[next].y2) <= yc) active.push_back(edges[next++]);
            active.erase(std::remove_if(active.begin(), active.end(),
                                        [&](const Edge& e) { return std::max(e.y1, e.y2) <= yc; }),
                         active.end());
            std::vector<double> xs;
            for (const auto& e : active)
                if ((e.y1 <= yc) != (e.y2 <= yc)) xs.push_back(e.x1 + (yc - e.y1) * (e.x2 - e.x1) / (e.y2 - e.y1));
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) add(r, xs[i], xs[i + 1]);
        }
    }
    // one ring round it
    std::set<int64_t> want;
    for (const auto& kv : rows)
        for (int d = -1; d <= 1; ++d)
            if (kv.first + d >= 0 && kv.first + d < ni) want.insert(kv.first + d);
    std::vector<Row> out;
    for (int64_t y : want) {
        Row row{static_cast<uint32_t>(y), {}};
        for (int d = -1; d <= 1; ++d) {
            auto it = rows.find(y + d);
            if (it == rows.end()) continue;
            for (const auto& [a, b] : it->second)
                row.spans.push_back({static_cast<uint32_t>(clamp_x(static_cast<double>(a) - 1)),
                                     static_cast<uint32_t>(clamp_x(static_cast<double>(b) + 1))});
        }
        merge_spans(row.spans);
        out.push_back(std::move(row));
    }
    return out;
}

size_t count_cover(const std::vector<Row>& c) {
    size_t k = 0;
    for (const auto& r : c)
        for (const auto& [a, b] : r.spans) k += b - a + 1;
    return k;
}

std::vector<uint64_t> wanted_ids(const Polygons& polys, int min_zoom, int max_zoom, std::string& err) {
    std::vector<std::pair<int, std::vector<Row>>> covers;
    size_t total = 0;
    for (int z = min_zoom; z <= max_zoom; ++z) {
        covers.push_back({z, cover(polys, z)});
        total += count_cover(covers.back().second);
        if (total > kMaxTiles) {
            err = std::to_string(total / 1000000 ? total / 1000000 : 1) +
                  "+ million tiles is more than this can hold; choose a smaller area, or cut it on a PC "
                  "with m5tab5/tools/plan_extracts.py";
            return {};
        }
    }
    std::vector<uint64_t> ids;
    ids.reserve(total);
    for (const auto& [z, c] : covers)
        for (const auto& row : c)
            for (const auto& [a, b] : row.spans)
                for (uint32_t x = a; x <= b; ++x) ids.push_back(zxy_to_id(z, x, row.y));
    std::sort(ids.begin(), ids.end());
    return ids;
}

// ---- reading an archive

bool FileSource::read(uint64_t off, uint64_t len, std::vector<uint8_t>& out, bool allow_short,
                      std::string& err) {
    std::ifstream in(path_, std::ios::binary);
    if (!in) {
        err = path_ + ": cannot open";
        return false;
    }
    in.seekg(static_cast<std::streamoff>(off));
    out.assign(len, 0);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(len));
    const auto got = static_cast<uint64_t>(std::max<std::streamsize>(0, in.gcount()));
    if (got != len && !(allow_short && got < len)) {
        err = "asked " + std::to_string(len) + " bytes at " + std::to_string(off) + ", got " + std::to_string(got);
        return false;
    }
    out.resize(got);
    return true;
}

bool open_archive(Source& src, Archive& a, std::string& err) {
    std::vector<uint8_t> first;
    if (!src.read(0, kRootMax, first, true, err)) return false;
    if (!parse_header(first.data(), first.size(), a.h, err)) return false;
    auto slice = [&](uint64_t off, uint64_t len, std::vector<uint8_t>& out) {
        if (off + len <= first.size()) {
            out.assign(first.begin() + static_cast<std::ptrdiff_t>(off),
                       first.begin() + static_cast<std::ptrdiff_t>(off + len));
            return true;
        }
        return src.read(off, len, out, false, err);
    };
    std::vector<uint8_t> raw, dec;
    if (!slice(a.h.root_off, a.h.root_len, raw) || !decompress(raw, a.h.internal, dec, err) ||
        !parse_dir(dec, a.root, err))
        return false;
    a.meta = "{}";
    if (a.h.meta_len) {
        std::string ignored;
        if (slice(a.h.meta_off, a.h.meta_len, raw) && decompress(raw, a.h.internal, dec, ignored)) {
            std::string m(dec.begin(), dec.end());
            const auto b = m.find_first_not_of(" \t\r\n");
            if (b != std::string::npos && m[b] == '{') a.meta = m;
        }
    }
    return true;
}

bool collect_tiles(Source& src, const Archive& a, const std::vector<uint64_t>& want, Tiles& t,
                   const Progress& progress, std::string& err) {
    struct Got { uint64_t id, off; uint32_t len; };
    std::vector<Got> got;
    std::vector<std::pair<uint64_t, uint64_t>> leaves;
    auto visit = [&](const Dir& d) {
        const size_t n = d.ids.size();
        for (size_t i = 0; i < n; ++i) {
            const uint64_t lo = d.ids[i];
            auto k = std::lower_bound(want.begin(), want.end(), lo);
            if (d.runs[i] > 0) {
                const uint64_t hi = lo + d.runs[i];
                for (; k != want.end() && *k < hi; ++k) got.push_back({*k, d.offs[i], static_cast<uint32_t>(d.lens[i])});
            } else {
                const uint64_t hi = i + 1 < n ? d.ids[i + 1] : UINT64_MAX;
                if (k != want.end() && *k < hi) leaves.push_back({a.h.leaf_off + d.offs[i], d.lens[i]});
            }
        }
    };
    visit(a.root);
    t.dir_bytes = 0;
    while (!leaves.empty()) {
        auto todo = std::move(leaves);
        leaves.clear();
        std::sort(todo.begin(), todo.end());
        std::vector<uint64_t> offs, lens;
        std::vector<size_t> order;
        for (size_t i = 0; i < todo.size(); ++i) {
            offs.push_back(todo[i].first);
            lens.push_back(todo[i].second);
            order.push_back(i);
        }
        for (const auto& q : gather(offs, lens, order)) {
            std::vector<uint8_t> b;
            if (!src.read(q.off, q.len, b, false, err)) return false;
            for (size_t i : q.items) {
                std::vector<uint8_t> raw(b.begin() + static_cast<std::ptrdiff_t>(offs[i] - q.off),
                                         b.begin() + static_cast<std::ptrdiff_t>(offs[i] - q.off + lens[i]));
                std::vector<uint8_t> dec;
                Dir d;
                if (!decompress(raw, a.h.internal, dec, err) || !parse_dir(dec, d, err)) return false;
                visit(d);
                t.dir_bytes += lens[i];
            }
            if (progress && !progress(t.dir_bytes, got.size())) {
                err = kCancelled;
                return false;
            }
        }
    }
    std::sort(got.begin(), got.end(), [](const Got& x, const Got& y) { return x.id < y.id; });
    t.ids.resize(got.size());
    t.offs.resize(got.size());
    t.lens.resize(got.size());
    for (size_t i = 0; i < got.size(); ++i) {
        t.ids[i] = got[i].id;
        t.offs[i] = got[i].off;
        t.lens[i] = got[i].len;
    }
    return true;
}

// ---- the file (planFiles with one band)

Plan plan_file(const Tiles& t, int max_zoom) {
    Plan p;
    p.tiles = t.ids.size();
    const double nmax = std::ldexp(1.0, max_zoom);
    uint64_t bytes = 0;
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    std::unordered_set<uint64_t> seen;
    for (size_t i = 0; i < t.ids.size(); ++i) {
        if (seen.insert(t.offs[i]).second) bytes += t.lens[i];
        int z;
        uint32_t x, y;
        id_to_zxy(t.ids[i], z, x, y);
        const double k = std::ldexp(1.0, max_zoom - z);
        x0 = std::min(x0, x * k);
        x1 = std::max(x1, x * k + k - 1);
        y0 = std::min(y0, y * k);
        y1 = std::max(y1, y * k + k - 1);
    }
    if (x0 == INFINITY) {
        x0 = 0;
        x1 = nmax - 1;
        y0 = 0;
        y1 = nmax - 1;
    }
    // src: web/index.html: a directory entry is a few bytes compressed;
    // 4 is generous.
    p.bytes = kHeaderLen + bytes + t.ids.size() * 4 + kRootMax;
    p.bounds[0] = x_to_lon(x0, nmax);
    p.bounds[1] = y_to_lat(y1 + 1, nmax);
    p.bounds[2] = x_to_lon(x1 + 1, nmax);
    p.bounds[3] = y_to_lat(y0, nmax);
    return p;
}

bool write_archive(Source& src, const Archive& a, const Tiles& t, const Plan& plan, int min_zoom,
                   int max_zoom, const std::string& extra_meta, const std::string& path,
                   const Progress& progress, WriteResult& result, std::string& err) {
    const size_t m = t.ids.size();
    // contents in source order, each once
    std::vector<size_t> perm(m);
    std::iota(perm.begin(), perm.end(), 0);
    std::stable_sort(perm.begin(), perm.end(), [&](size_t x, size_t y) { return t.offs[x] < t.offs[y]; });
    std::vector<uint64_t> new_off(m), c_off, c_len;
    uint64_t data_len = 0, cur = 0;
    bool have_prev = false;
    uint64_t prev = 0;
    for (size_t p : perm) {
        const uint64_t o = t.offs[p];
        if (!have_prev || o != prev) {
            cur = data_len;
            data_len += t.lens[p];
            c_off.push_back(o);
            c_len.push_back(t.lens[p]);
            prev = o;
            have_prev = true;
        }
        new_off[p] = cur;
    }
    // entries, runs of one content folded
    Dir d;
    uint64_t addressed = 0, next_new = 0;
    uint8_t clustered = 1;
    for (size_t p = 0; p < m; ++p) {
        const uint64_t id = t.ids[p], len = t.lens[p], o = new_off[p];
        ++addressed;
        if (o == next_new) next_new += len;
        else if (o > next_new) clustered = 0;
        if (!d.ids.empty()) {
            const size_t k = d.ids.size() - 1;
            if (d.offs[k] == o && d.ids[k] + d.runs[k] == id && d.runs[k] < 4294967295u) {
                ++d.runs[k];
                continue;
            }
        }
        d.ids.push_back(id);
        d.runs.push_back(1);
        d.lens.push_back(len);
        d.offs.push_back(o);
    }
    std::vector<uint8_t> root, leaves, meta_bytes;
    if (!build_dirs(d, root, leaves)) {
        err = "could not compress the directories";
        return false;
    }
    std::string meta = a.meta;
    if (!extra_meta.empty()) {
        const auto open = meta.find('{');
        const auto body = meta.find_first_not_of(" \t\r\n", open + 1);
        const bool empty = body == std::string::npos || meta[body] == '}';
        meta.insert(open + 1, extra_meta + (empty ? "" : ","));
    }
    if (!gzip(std::vector<uint8_t>(meta.begin(), meta.end()), meta_bytes)) {
        err = "could not compress the metadata";
        return false;
    }
    Header h;
    h.root_off = kHeaderLen;
    h.root_len = root.size();
    h.meta_off = h.root_off + root.size();
    h.meta_len = meta_bytes.size();
    h.leaf_off = h.meta_off + meta_bytes.size();
    h.leaf_len = leaves.size();
    h.data_off = h.leaf_off + leaves.size();
    h.data_len = data_len;
    h.addressed = addressed;
    h.entries = d.ids.size();
    h.contents = c_off.size();
    h.clustered = clustered;
    h.internal = kCompressGzip;
    h.tile_comp = a.h.tile_comp;
    h.tile_type = a.h.tile_type;
    h.min_zoom = static_cast<uint8_t>(min_zoom);
    h.max_zoom = static_cast<uint8_t>(max_zoom);
    h.min_lon = plan.bounds[0];
    h.min_lat = plan.bounds[1];
    h.max_lon = plan.bounds[2];
    h.max_lat = plan.bounds[3];
    h.center_zoom = static_cast<uint8_t>(
        std::max(min_zoom, std::min(max_zoom, a.h.center_zoom ? static_cast<int>(a.h.center_zoom) : max_zoom)));
    h.center_lon = (plan.bounds[0] + plan.bounds[2]) / 2;
    h.center_lat = (plan.bounds[1] + plan.bounds[3]) / 2;
    const uint64_t total = h.data_off + data_len;
    result.bytes = total;

    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec) && std::filesystem::file_size(path, ec) == total) {
        result.skipped = true;
        return true;
    }
    const std::string part = path + ".part";
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    if (!out) {
        err = part + ": cannot write";
        return false;
    }
    auto write = [&](const std::vector<uint8_t>& b) {
        out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    };
    write(write_header(h));
    write(root);
    write(meta_bytes);
    write(leaves);
    uint64_t done = h.data_off;
    std::vector<uint64_t> abs_off(c_off.size());
    std::vector<size_t> order(c_off.size());
    for (size_t i = 0; i < c_off.size(); ++i) {
        abs_off[i] = c_off[i] + a.h.data_off;
        order[i] = i;
    }
    bool ok = true;
    for (const auto& q : gather(abs_off, c_len, order)) {
        std::vector<uint8_t> b;
        if (!src.read(q.off, q.len, b, false, err)) {
            ok = false;
            break;
        }
        for (size_t i : q.items) {
            const uint64_t at = abs_off[i] - q.off;
            out.write(reinterpret_cast<const char*>(b.data() + at), static_cast<std::streamsize>(c_len[i]));
            done += c_len[i];
        }
        if (!out) {
            err = part + ": write failed (card full?)";
            ok = false;
            break;
        }
        if (progress && !progress(done, total)) {
            err = kCancelled;
            ok = false;
            break;
        }
    }
    out.close();
    if (ok && !out) {
        err = part + ": write failed (card full?)";
        ok = false;
    }
    if (!ok) {
        std::filesystem::remove(part, ec);
        return false;
    }
    std::filesystem::rename(part, path, ec);
    if (ec) {
        err = path + ": " + ec.message();
        std::filesystem::remove(part, ec);
        return false;
    }
    return true;
}

// ---- names and dates

std::string data_date(const std::string& meta, const std::string& url) {
    for (const char* key : {"\"planetiler:osm:osmosisreplicationtime\"", "\"osm:replication_time\""}) {
        auto k = meta.find(key);
        if (k == std::string::npos) continue;
        k = meta.find('"', meta.find(':', k + std::strlen(key)) + 1);
        if (k == std::string::npos) continue;
        const std::string v = meta.substr(k + 1, 10);
        if (v.size() == 10 && v[4] == '-' && v[7] == '-' &&
            std::all_of(v.begin(), v.end(), [](char c) { return (c >= '0' && c <= '9') || c == '-'; }))
            return v.substr(0, 4) + v.substr(5, 2) + v.substr(8, 2);
    }
    // a daily build's own name: ".../20261203.pmtiles", the digits whole
    const auto end = url.find(".pmtiles");
    if (end != std::string::npos && end >= 8) {
        const std::string d = url.substr(end - 8, 8);
        const bool digits = std::all_of(d.begin(), d.end(), [](char c) { return c >= '0' && c <= '9'; });
        const bool starts = end == 8 || url[end - 9] == '/';
        const auto after = end + 8;
        const bool ends = after == url.size() || url[after] == '?' || url[after] == '#';
        if (digits && starts && ends) return d;
    }
    return "";
}

// U+00C0..U+024F with their marks removed, from Python's unicodedata NFD
// (and the few with no decomposition by hand: AE O-stroke D-stroke L-stroke
// sharp-s thorn...). '*' is not a letter.
static const char kLatin[] =
    "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo*ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi**JjKkkLlLlLl*"
    "*LlNnNnNn*NnOoOoOoOoRrRrRrSsSsSsSsTtTt**UuUuUuUuUuUuWwYyYZzZzZzs"
    "********************************Oo*************Uu***************"
    "*************AaIiOoUuUuUuUuUu*AaAa****GgKkOoOo**j***Gg**NnAa****"
    "AaAaEeEeIiIiOoOoRrRrUuUuSsTt**Hh******AaEeOoOoOoOoYy************"
    "****************";

std::string fold(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out += static_cast<char>(std::tolower(c));
            ++i;
            continue;
        }
        size_t n = (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 1;
        if (i + n > s.size()) n = s.size() - i;
        uint32_t cp = n == 2 ? (c & 0x1fu) << 6 | (static_cast<unsigned char>(s[i + 1]) & 0x3fu) : 0;
        if (n == 2 && cp >= 0xc0 && cp < 0xc0 + sizeof(kLatin) - 1 && kLatin[cp - 0xc0] != '*') {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(kLatin[cp - 0xc0])));
        } else {
            out.append(s, i, n);
        }
        i += n;
    }
    return out;
}

std::string slug(const std::string& name) {
    const std::string s = fold(name);
    std::string out;
    bool dash = false;
    for (unsigned char c : s) {
        if (std::isalnum(c) && c < 0x80) {
            if (dash && !out.empty()) out += '-';
            dash = false;
            out += static_cast<char>(std::tolower(c));
        } else if (c < 0x80 || (c & 0xc0) == 0xc0) {
            dash = true;        /* a separator, or the start of a letter fold() kept */
        }
    }
    return out.empty() ? "region" : out;
}

int64_t retry_after_ms(const std::string& header, int attempt, int64_t now) {
    const int64_t backoff = 1000 * (int64_t{1} << attempt);
    const auto b = header.find_first_not_of(" \t");
    if (b == std::string::npos) return backoff;
    const auto e = header.find_last_not_of(" \t");
    const std::string v = header.substr(b, e - b + 1);
    int64_t ms;
    if (std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        ms = v.size() > 9 ? kRetryMaxMs : std::stoll(v) * 1000;
    } else {
        // an HTTP date: "Sat, 05 Dec 2026 00:01:00 GMT"
        std::tm tm{};
        char mon[4] = {0};
        int day, year, hh, mm, ss;
        if (std::sscanf(v.c_str(), "%*3s, %d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6)
            return backoff;
        static const char* kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
        const char* at = std::strstr(kMonths, mon);
        if (!at || mon[0] == 0) return backoff;
        tm.tm_year = year - 1900;
        tm.tm_mon = static_cast<int>((at - kMonths) / 3);
        tm.tm_mday = day;
        tm.tm_hour = hh;
        tm.tm_min = mm;
        tm.tm_sec = ss;
#if defined(_WIN32)
        const int64_t when = _mkgmtime(&tm);
#else
        const int64_t when = timegm(&tm);
#endif
        ms = (when - now) * 1000;
    }
    return std::max(backoff, std::min(kRetryMaxMs, ms));
}

} // namespace errant::extract
