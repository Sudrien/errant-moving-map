/*
 * map_fetch.cpp -- see map_fetch.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "map_fetch.h"

#include "mini_json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace errant::fetch {
namespace {

namespace fs = std::filesystem;

bool read_file(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

void write_file(const fs::path& p, const std::string& text) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".new";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) return;
    }
    fs::rename(tmp, p, ec);
}

/* base_url + name, a slash between them if base_url lacks one. */
std::string join(const std::string& base, const std::string& name) {
    return !base.empty() && base.back() == '/' ? base + name : base + "/" + name;
}

/* The network first, the cache when it fails; a good fetch refreshes the
 * cache. `check` says whether a body is usable before it is kept. */
template <typename Check>
bool get_cached(Http& http, const std::string& url, const fs::path& cached, std::string& body, Check check,
                std::string& err) {
    std::string net_err;
    if (http.get(url, body, net_err) && check(body)) {
        write_file(cached, body);
        return true;
    }
    if (read_file(cached, body) && check(body)) return true;
    err = net_err.empty() ? url + ": not usable" : net_err;
    return false;
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", c);
            out += b;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out;
}

bool ring_of(const json::Value& v, extract::Ring& r) {
    if (v.type != json::Value::Type::Array) return false;
    for (const auto& pt : v.array) {
        if (pt.type != json::Value::Type::Array || pt.array.size() < 2 ||
            pt.array[0].type != json::Value::Type::Number || pt.array[1].type != json::Value::Type::Number)
            return false;
        r.push_back({pt.array[0].number, pt.array[1].number});
    }
    return true;
}

bool polygon_of(const json::Value& v, extract::Polygon& p) {
    if (v.type != json::Value::Type::Array) return false;
    for (const auto& ring : v.array) {
        p.emplace_back();
        if (!ring_of(ring, p.back())) return false;
    }
    return true;
}

bool polys_of(const json::Value& g, extract::Polygons& out, std::string& err) {
    if (g.type != json::Value::Type::Object) {
        err = "not GeoJSON";
        return false;
    }
    const std::string type = g.str("type");
    if (type == "Polygon" || type == "MultiPolygon") {
        const json::Value* c = g.get("coordinates");
        if (!c || c->type != json::Value::Type::Array) {
            err = "a " + type + " with no coordinates";
            return false;
        }
        if (type == "Polygon") {
            out.emplace_back();
            if (polygon_of(*c, out.back())) return true;
        } else {
            bool ok = true;
            for (const auto& p : c->array) {
                out.emplace_back();
                ok = ok && polygon_of(p, out.back());
            }
            if (ok) return true;
        }
        err = "bad coordinates";
        return false;
    }
    if (type == "Feature") {
        const json::Value* geom = g.get("geometry");
        return geom && polys_of(*geom, out, err);
    }
    if (type == "FeatureCollection" || type == "GeometryCollection") {
        const json::Value* list = g.get(type == "FeatureCollection" ? "features" : "geometries");
        if (!list || list->type != json::Value::Type::Array) {
            err = "an empty " + type;
            return false;
        }
        for (const auto& item : list->array)
            if (!polys_of(item, out, err)) return false;
        return true;
    }
    err = "not an area: " + type;
    return false;
}

} // namespace

bool polygons_of(const std::string& geojson, extract::Polygons& out, std::string& err) {
    json::Value v;
    out.clear();
    if (!json::parse(geojson, v, err)) return false;
    if (!polys_of(v, out, err)) return false;
    double b[4];
    if (!extract::bounds_of(out, b)) {
        err = "it has no area";
        return false;
    }
    return true;
}

bool RegionIndex::parse(const std::string& text, std::string& err) {
    json::Value v;
    if (!json::parse(text, v, err)) return false;
    if (v.type != json::Value::Type::Array) {
        err = "the region index is not a list";
        return false;
    }
    std::vector<Region> out;
    for (const auto& e : v.array) {
        if (e.type != json::Value::Type::Object) continue;
        Region r;
        r.key = e.str("k");
        r.code = e.str("c");
        r.name = e.str("n");
        r.country = e.str("a");
        r.country_code = e.str("ac");
        const json::Value* b = e.get("b");
        if (r.key.empty() || r.name.empty() || !b || b->type != json::Value::Type::Array || b->array.size() != 4)
            continue;
        for (int k = 0; k < 4; ++k) r.b[k] = b->array[k].number;
        r.folded = extract::fold(r.name);
        r.folded_code = extract::fold(r.code);
        r.folded_country = extract::fold(r.country);
        out.push_back(std::move(r));
    }
    if (out.empty()) {
        err = "the region index has no regions";
        return false;
    }
    regions_ = std::move(out);
    return true;
}

bool RegionIndex::load(Http& http, const std::string& base_url, const std::string& cache_dir, std::string& err) {
    std::string body, parse_err;
    auto check = [&](const std::string& t) { return parse(t, parse_err); };
    if (get_cached(http, join(base_url, "index.json"), fs::path(cache_dir) / "index.json", body, check, err))
        return true;
    if (!parse_err.empty()) err += " (" + parse_err + ")";
    return false;
}

std::vector<const Region*> RegionIndex::search(const std::string& query, size_t max) const {
    std::string q = extract::fold(query);
    auto trim = [](std::string s) {
        const auto b = s.find_first_not_of(' ');
        const auto e = s.find_last_not_of(' ');
        return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    };
    q = trim(q);
    if (q.empty()) return {};
    std::string state = q, country;
    bool has_country = false;
    if (const auto c = q.rfind(','); c != std::string::npos) {
        state = trim(q.substr(0, c));
        country = trim(q.substr(c + 1));
        has_country = true;
    }
    std::vector<std::pair<double, const Region*>> scored;
    for (const auto& e : regions_) {
        if (has_country && !(!e.country.empty() &&
                             (e.folded_country.compare(0, country.size(), country) == 0 ||
                              country == extract::fold(e.country_code))))
            continue;
        int s = -1;
        if (e.folded_code == state) s = 0;
        else if (e.folded == state) s = 1;
        else if (e.folded.compare(0, state.size(), state) == 0) s = 2;
        else if (e.folded.find(state) != std::string::npos) s = 3;
        if (s >= 0) scored.push_back({s + (e.country.empty() ? 0.0 : 0.5), &e});
    }
    auto area = [](const Region* r) { return (r->b[2] - r->b[0]) * (r->b[3] - r->b[1]); };
    std::stable_sort(scored.begin(), scored.end(), [&](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        return area(a.second) > area(b.second);
    });
    std::vector<const Region*> out;
    for (size_t i = 0; i < scored.size() && i < max; ++i) out.push_back(scored[i].second);
    return out;
}

bool load_outline(Http& http, const std::string& base_url, const std::string& cache_dir, const Region& r,
                  extract::Polygons& out, std::string& err) {
    std::string body, parse_err;
    auto check = [&](const std::string& t) { return polygons_of(t, out, parse_err); };
    const std::string file = r.key + ".json";
    if (get_cached(http, join(base_url, file), fs::path(cache_dir) / file, body, check, err)) return true;
    if (!parse_err.empty()) err += " (" + parse_err + ")";
    return false;
}

extract::Polygons cells_box(const std::vector<uint32_t>& cells) {
    const double n = 1 << kGridZoom;
    double x0 = n, x1 = 0, y0 = n, y1 = 0;
    for (const uint32_t c : cells) {
        x0 = std::min<double>(x0, c >> 8);
        x1 = std::max<double>(x1, (c >> 8) + 1);
        y0 = std::min<double>(y0, c & 0xff);
        y1 = std::max<double>(y1, (c & 0xff) + 1);
    }
    return extract::box_polygon(extract::x_to_lon(x0, n), extract::y_to_lat(y1, n), extract::x_to_lon(x1, n),
                                extract::y_to_lat(y0, n));
}

std::vector<uint32_t> around_cells(double lat, double lon) {
    const double n = 1 << kGridZoom;
    // the cell corner nearest the position: the block of four round it
    const int x0 = static_cast<int>(std::floor(extract::lon_to_x(lon, n) - 0.5));
    int y0 = static_cast<int>(std::floor(extract::lat_to_y(lat, n) - 0.5));
    y0 = std::max(0, std::min(static_cast<int>(n) - 2, y0));
    std::vector<uint32_t> cells;
    for (int dx = 0; dx < 2; ++dx)
        for (int dy = 0; dy < 2; ++dy) {
            const uint32_t x = static_cast<uint32_t>((x0 + dx + static_cast<int>(n)) % static_cast<int>(n));
            cells.push_back(x << 8 | static_cast<uint32_t>(y0 + dy));
        }
    std::sort(cells.begin(), cells.end());
    return cells;
}

std::vector<uint64_t> grid_ids(const extract::Polygons& p, std::string& err) {
    // the zoom-8 tiles the area's zoom-14 cover touches
    std::vector<uint32_t> cells;
    for (const auto& row : extract::cover(p, kMaxZoom)) {
        for (const auto& sp : row.spans) {
            for (uint32_t x = sp.first >> (kMaxZoom - kGridZoom); x <= sp.second >> (kMaxZoom - kGridZoom); ++x)
                cells.push_back(x << 8 | row.y >> (kMaxZoom - kGridZoom));
        }
    }
    return grid_ids(std::move(cells), err);
}

std::vector<uint64_t> grid_ids(std::vector<uint32_t> cells, std::string& err) {
    std::sort(cells.begin(), cells.end());
    cells.erase(std::unique(cells.begin(), cells.end()), cells.end());
    const size_t per = (1u << 2 * (kOverviewZoom - kGridZoom)) + (1u << 2 * (kMaxZoom - kGridZoom));
    if (cells.size() * per > extract::kMaxTiles) {
        err = "too big for here: " + std::to_string(cells.size()) + " pieces; a country is for plan_extracts.py";
        return {};
    }
    std::vector<uint64_t> ids;
    ids.reserve(cells.size() * per);
    for (const uint32_t c : cells) {
        const uint32_t cx = c >> 8, cy = c & 0xff;
        for (const int z : {kOverviewZoom, kMaxZoom}) {
            const uint32_t k = 1u << (z - kGridZoom);
            for (uint32_t y = cy * k; y < cy * k + k; ++y)
                for (uint32_t x = cx * k; x < cx * k + k; ++x) ids.push_back(extract::zxy_to_id(z, x, y));
        }
    }
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::string grid_name(uint32_t x, uint32_t y, const std::string& date) {
    return std::to_string(kGridZoom) + "-" + std::to_string(x) + "-" + std::to_string(y) + "_" +
           std::to_string(kOverviewZoom) + "-" + std::to_string(kMaxZoom) + "_" + date + ".pmtiles";
}

bool Fetch::plan(Http& http, const std::string& source_url, const Job& job, PlanInfo& info,
                 const extract::Progress& progress, std::string& err) {
    job_ = job;
    pieces_.clear();
    src_ = http.open(source_url);
    if (!src_ || !extract::open_archive(*src_, arch_, err)) return false;
    if (arch_.h.max_zoom < kMaxZoom) {
        err = "the source stops at zoom " + std::to_string(arch_.h.max_zoom) + "; the map needs 14";
        return false;
    }
    auto want = job.cells.empty() ? grid_ids(job.polys, err) : grid_ids(job.cells, err);
    if (want.empty()) {
        if (err.empty()) err = "the area covers no tiles";
        return false;
    }
    const bool names = arch_.h.min_zoom <= kNameZoom;
    if (names) {
        auto z6 = extract::wanted_ids(job.polys, kNameZoom, kNameZoom, err);
        want.insert(want.end(), z6.begin(), z6.end());
        std::sort(want.begin(), want.end());
    }
    extract::Tiles all;
    if (!extract::collect_tiles(*src_, arch_, want, all, progress, err)) return false;
    if (all.ids.empty()) {
        err = "the build has no tiles there";
        return false;
    }

    info_.data_date = extract::data_date(arch_.meta, source_url);
    std::string date = info_.data_date;
    if (date.empty()) {
        // today's date when the build does not say, as the page does
        char b[16];
        const std::time_t now = std::time(nullptr);
        std::strftime(b, sizeof(b), "%Y%m%d", std::gmtime(&now));
        date = b;
    }

    // into pieces: the names file, then each zoom-8 tile's, in order
    std::map<uint32_t, size_t> at;
    Piece z6;
    z6.name = job.stem + "_" + std::to_string(kNameZoom) + "_" + date + ".pmtiles";
    z6.min_zoom = z6.max_zoom = kNameZoom;
    for (size_t i = 0; i < all.ids.size(); ++i) {
        int z;
        uint32_t x, y;
        extract::id_to_zxy(all.ids[i], z, x, y);
        Piece* p = &z6;
        if (z >= kGridZoom) {
            const uint32_t cx = x >> (z - kGridZoom), cy = y >> (z - kGridZoom);
            auto it = at.find(cx << 8 | cy);
            if (it == at.end()) {
                it = at.emplace(cx << 8 | cy, pieces_.size()).first;
                pieces_.emplace_back();
                pieces_.back().name = grid_name(cx, cy, date);
                pieces_.back().min_zoom = kOverviewZoom;
                pieces_.back().max_zoom = kMaxZoom;
            }
            p = &pieces_[it->second];
        }
        p->tiles.ids.push_back(all.ids[i]);
        p->tiles.offs.push_back(all.offs[i]);
        p->tiles.lens.push_back(all.lens[i]);
    }
    std::sort(pieces_.begin(), pieces_.end(), [](const Piece& a, const Piece& b) { return a.name < b.name; });
    if (!z6.tiles.ids.empty()) pieces_.insert(pieces_.begin(), std::move(z6));

    info_.tiles = 0;
    info_.bytes = 0;
    info_.pieces = 0;
    for (auto& p : pieces_) {
        p.plan = extract::plan_file(p.tiles, p.max_zoom);
        info_.tiles += p.plan.tiles;
        info_.bytes += p.plan.bytes;
        if (p.min_zoom >= kGridZoom) {
            if (!info_.pieces) info_.file_name = p.name;
            info_.pieces++;
        }
    }
    info = info_;
    return true;
}

bool Fetch::download(const std::string& out_dir, const extract::Progress& progress,
                     const std::function<void(const std::string&)>& on_file, size_t& skipped, std::string& err) {
    if (!src_) {
        err = "nothing planned";
        return false;
    }
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    // No time made, and in a piece no region: the same piece is the same
    // bytes whichever download made it, so write_archive's size check
    // keeps it. The names file says its region.
    const std::string source = "\"source\":\"" + json_escape(src_->url()) + "\"";
    std::string meta = "\"errant:extract\":{\"region\":\"" + json_escape(job_.name) + "\"";
    if (!job_.code.empty()) meta += ",\"code\":\"" + json_escape(job_.code) + "\"";
    meta += "," + source + "}";
    const std::string piece_meta = "\"errant:extract\":{" + source + "}";
    skipped = 0;
    uint64_t base = 0;
    for (const auto& p : pieces_) {
        // one at a time: a piece written is kept, and a second try skips
        // it (write_archive: already there at exactly this size)
        // a grid piece in its column's folder, 8/<x>/ (mapgrid.h: FAT32's
        // 65,534 entries a folder would not hold the world's pieces)
        fs::path dir = out_dir;
        if (p.min_zoom >= kGridZoom) {
            dir /= std::to_string(kGridZoom);
            dir /= p.name.substr(p.name.find('-') + 1, p.name.find('-', p.name.find('-') + 1) - p.name.find('-') - 1);
            fs::create_directories(dir, ec);
        }
        const std::string path = (dir / p.name).string();
        extract::WriteResult r;
        const auto step = [&](uint64_t done, uint64_t) { return progress(base + std::min(done, p.plan.bytes), info_.bytes); };
        if (!extract::write_archive(*src_, arch_, p.tiles, p.plan, p.min_zoom, p.max_zoom,
                                    p.min_zoom >= kGridZoom ? piece_meta : meta, path, step, r, err))
            return false;
        if (r.skipped) skipped++;
        if (on_file) on_file(path);
        base += p.plan.bytes;
    }
    return true;
}

std::string fmt_bytes(uint64_t v) {
    if (v < 1000) return std::to_string(v) + " B";
    static const char* kUnits[] = {"kB", "MB", "GB", "TB"};
    double d = static_cast<double>(v);
    int i = -1;
    do {
        d /= 1000;
        ++i;
    } while (d >= 1000 && i < 3);
    char b[32];
    std::snprintf(b, sizeof(b), d < 10 ? "%.2f %s" : d < 100 ? "%.1f %s" : "%.0f %s", d, kUnits[i]);
    return b;
}

} // namespace errant::fetch
