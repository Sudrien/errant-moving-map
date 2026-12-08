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

extract::Polygons around(double lat, double lon, double km) {
    // src: the WGS84 lengths of a degree of latitude (110.574 km) and of
    // longitude at the equator (111.320 km), the usual approximation.
    const double dlat = km / 2 / 110.574;
    const double c = std::cos(lat * 3.14159265358979323846 / 180);
    const double dlon = km / 2 / (111.320 * std::max(c, 0.01));
    return extract::box_polygon(std::max(-180.0, lon - dlon), std::max(-85.0, lat - dlat),
                                std::min(180.0, lon + dlon), std::min(85.0, lat + dlat));
}

bool Fetch::plan(Http& http, const std::string& source_url, const Job& job, PlanInfo& info,
                 const extract::Progress& progress, std::string& err) {
    job_ = job;
    src_ = http.open(source_url);
    if (!src_ || !extract::open_archive(*src_, arch_, err)) return false;
    if (arch_.h.max_zoom < kMaxZoom) {
        err = "the source stops at zoom " + std::to_string(arch_.h.max_zoom) + "; the map needs 14";
        return false;
    }
    const int min_zoom = std::max(kMinZoom, static_cast<int>(arch_.h.min_zoom));
    const auto want = extract::wanted_ids(job.polys, min_zoom, kMaxZoom, err);
    if (want.empty()) {
        if (err.empty()) err = "the area covers no tiles";
        return false;
    }
    if (!extract::collect_tiles(*src_, arch_, want, tiles_, progress, err)) return false;
    if (tiles_.ids.empty()) {
        err = "the build has no tiles there";
        return false;
    }
    plan_ = extract::plan_file(tiles_, kMaxZoom);
    info_.data_date = extract::data_date(arch_.meta, source_url);
    std::string date = info_.data_date;
    if (date.empty()) {
        // today's date when the build does not say, as the page does
        char b[16];
        const std::time_t now = std::time(nullptr);
        std::strftime(b, sizeof(b), "%Y%m%d", std::gmtime(&now));
        date = b;
    }
    const std::string zl = min_zoom == kMaxZoom ? "z14" : "z" + std::to_string(min_zoom) + "-14";
    info_.file_name = job.stem + "_" + zl + "_" + date + ".pmtiles";
    info_.tiles = plan_.tiles;
    info_.bytes = plan_.bytes;
    info = info_;
    return true;
}

bool Fetch::download(const std::string& out_dir, const extract::Progress& progress, std::string& path,
                     bool& skipped, std::string& err) {
    if (!src_) {
        err = "nothing planned";
        return false;
    }
    std::error_code ec;
    fs::create_directories(out_dir, ec);
    path = (fs::path(out_dir) / info_.file_name).string();
    char made[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(made, sizeof(made), "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&now));
    // the page's extractMeta(), from here
    std::string meta = "\"errant:extract\":{\"region\":\"" + json_escape(job_.name) + "\"";
    if (!job_.code.empty()) meta += ",\"code\":\"" + json_escape(job_.code) + "\"";
    meta += ",\"source\":\"" + json_escape(src_->url()) + "\",\"made\":\"" + made +
            "\",\"by\":\"errant-moving-map cardputerzero\"}";
    const int min_zoom = std::max(kMinZoom, static_cast<int>(arch_.h.min_zoom));
    extract::WriteResult r;
    if (!extract::write_archive(*src_, arch_, tiles_, plan_, min_zoom, kMaxZoom, meta, path, progress, r, err))
        return false;
    skipped = r.skipped;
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
