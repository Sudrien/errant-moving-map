/*
 * errant_map_check.cpp -- the map engine on m5tab5/test/fixture.pmtiles,
 * with no LVGL, display, keyboard or receiver: one 320 x 110 frame (the
 * map between the title and nav bars) with a fine fix at the archive's
 * middle, written as a PPM and checked -- the map drew something, and the
 * marker is blue at the centre. Then the night palette, which must differ.
 *
 * Then the map downloads' core (src/map/pmtiles_extract, map_fetch,
 * mini_json): the maps page's own test cases from
 * m5tab5/test/webextracttest.js -- tile ids, the cover of a box, a
 * sliver and a hole, mainland, dates, retry waits -- the region search,
 * and the fixture cut to a box through Fetch, every tile of the result
 * compared byte for byte with the source by mapcore's reader, a
 * different implementation; a second download kept, not fetched.
 *
 *   errant_map_check OUT.ppm ARCHIVE.pmtiles WORKDIR
 *
 * SPDX-License-Identifier: MIT
 */
#include "map_engine.h"
#include "map_fetch.h"
#include "pmtiles_extract.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

#include "draw.h"
#include "maptile.h"

namespace {

constexpr int kW = 320;
constexpr int kH = 110;

int failures = 0;
#define CHECK(c, ...) do { if (!(c)) { ++failures; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
    std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

bool write_ppm(const char* path, const std::vector<uint16_t>& px) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", kW, kH);
    for (uint16_t p : px) {
        const unsigned char rgb[3] = { static_cast<unsigned char>((p >> 11) << 3),
                                       static_cast<unsigned char>(((p >> 5) & 63) << 2),
                                       static_cast<unsigned char>((p & 31) << 3) };
        std::fwrite(rgb, 1, 3, f);
    }
    return std::fclose(f) == 0;
}

int distinct(const std::vector<uint16_t>& px) {
    std::vector<bool> seen(65536);
    int n = 0;
    for (uint16_t p : px) if (!seen[p]) { seen[p] = true; ++n; }
    return n;
}

namespace ex = errant::extract;
namespace ft = errant::fetch;

void ids() {
    const int known[][4] = {{0, 0, 0, 0}, {1, 0, 0, 1}, {1, 0, 1, 2}, {1, 1, 1, 3}, {1, 1, 0, 4}, {2, 0, 0, 5}, {3, 0, 0, 21}};
    for (const auto& k : known) {
        CHECK(ex::zxy_to_id(k[0], k[1], k[2]) == static_cast<uint64_t>(k[3]), "zxy_to_id(%d,%d,%d)", k[0], k[1], k[2]);
        int z;
        uint32_t x, y;
        ex::id_to_zxy(k[3], z, x, y);
        CHECK(z == k[0] && x == static_cast<uint32_t>(k[1]) && y == static_cast<uint32_t>(k[2]), "id_to_zxy(%d)", k[3]);
    }
    uint32_t seed = 7;
    auto rnd = [&](uint32_t n) { seed = seed * 1103515245u + 12345u; return (seed >> 8) % n; };
    int bad = 0;
    for (int i = 0; i < 5000; ++i) {
        const int z = static_cast<int>(rnd(18));
        const uint32_t n = 1u << z, x = rnd(n), y = rnd(n);
        int zz;
        uint32_t xx, yy;
        ex::id_to_zxy(ex::zxy_to_id(z, x, y), zz, xx, yy);
        if (zz != z || xx != x || yy != y) ++bad;
    }
    CHECK(bad == 0, "%d of 5000 ids did not come back", bad);
}

void covering() {
    const double n = 1024;
    const auto box = ex::box_polygon(ex::x_to_lon(100.2, n), ex::y_to_lat(202.8, n), ex::x_to_lon(104.8, n),
                                     ex::y_to_lat(200.2, n));
    const auto c = ex::cover(box, 10);
    CHECK(ex::count_cover(c) == 7 * 5, "a 5 x 3 box covers 7 x 5 with its ring: %zu", ex::count_cover(c));
    CHECK(!c.empty() && c.front().y == 199 && c.back().y == 203 && c.front().spans[0].first == 99 &&
              c.front().spans[0].second == 105, "the ring is one tile all round");
    auto ll = [&](double x, double y) { return std::make_pair(ex::x_to_lon(x, n), ex::y_to_lat(y, n)); };
    const ex::Polygons tri{{{ll(10.5, 10.5), ll(30.5, 40.5), ll(10.6, 10.6), ll(10.5, 10.5)}}};
    std::set<uint32_t> rows;
    for (const auto& r : ex::cover(tri, 10)) rows.insert(r.y);
    bool all = true;
    for (uint32_t y = 10; y <= 40; ++y) all = all && rows.count(y);
    CHECK(all, "a sliver keeps every row it crosses");
    auto sq = [&](double a, double b) {
        return ex::Ring{ll(500 + a, 500 + a), ll(500 + b, 500 + a), ll(500 + b, 500 + b), ll(500 + a, 500 + b),
                        ll(500 + a, 500 + a)};
    };
    const ex::Polygons holed{{sq(0, 10), sq(2, 8)}};
    size_t spans505 = 0;
    for (const auto& r : ex::cover(holed, 10))
        if (r.y == 505) spans505 = r.spans.size();
    CHECK(spans505 == 2, "a hole splits the row: %zu spans", spans505);
    const ex::Polygons parts{ex::box_polygon(0, 0, 10, 10)[0], ex::box_polygon(11, 0, 12, 1)[0],
                             ex::box_polygon(40, 0, 41, 1)[0]};
    CHECK(ex::mainland(parts).size() == 2, "mainland keeps the near island, not the far one");
}

void naming() {
    const std::string pm = R"({"planetiler:osm:osmosisreplicationtime":"2026-12-03T05:00:00Z"})";
    CHECK(ex::data_date(pm, "x") == "20261203", "the date from Protomaps metadata");
    CHECK(ex::data_date("{}", "https://build.protomaps.com/20261130.pmtiles") == "20261130", "a daily build's name");
    CHECK(ex::data_date(pm, "https://build.protomaps.com/20261130.pmtiles") == "20261203", "the metadata wins");
    CHECK(ex::data_date("{}", "https://data.source.coop/protomaps/openstreetmap/v4.pmtiles").empty(), "no date");
    CHECK(ex::data_date("{}", "https://x/a20261130.pmtiles").empty(), "eight digits inside a name are no date");
    CHECK(ex::retry_after_ms("", 0, 0) == 1000 && ex::retry_after_ms("", 2, 0) == 4000, "1, 2, 4 s");
    CHECK(ex::retry_after_ms("30", 0, 0) == 30000, "Retry-After in seconds");
    CHECK(ex::retry_after_ms("0", 1, 0) == 2000, "never less than the backoff");
    // Sat, 05 Dec 2026 00:00:00 GMT
    CHECK(ex::retry_after_ms("Sat, 05 Dec 2026 00:01:00 GMT", 0, 1796428800) == 60000, "Retry-After as a date");
    CHECK(ex::retry_after_ms("9999", 0, 0) == ex::kRetryMaxMs, "held to five minutes");
    CHECK(ex::retry_after_ms("soon", 1, 0) == 2000, "nonsense is the backoff");
    CHECK(ex::slug("Qu\xc3\xa9" "bec") == "quebec", "slug folds accents: %s", ex::slug("Qu\xc3\xa9" "bec").c_str());
    CHECK(ex::slug("S\xc3\xa3o Paulo, Brazil") == "sao-paulo-brazil", "slug: %s", ex::slug("S\xc3\xa3o Paulo, Brazil").c_str());
    CHECK(ft::fmt_bytes(999) == "999 B" && ft::fmt_bytes(1234567) == "1.23 MB", "fmt_bytes");
}

void regions() {
    const std::string index = R"([
      {"k":"c-USA","c":"US","n":"United States of America","b":[-179.1,18.9,179.8,71.4]},
      {"k":"c-GEO","c":"GE","n":"Georgia","b":[40.0,41.0,46.7,43.6]},
      {"k":"s-US-GA","c":"US-GA","n":"Georgia","a":"United States of America","ac":"US","b":[-85.6,30.4,-80.8,35.0]},
      {"k":"s-CA-QC","c":"CA-QC","n":"Québec","a":"Canada","ac":"CA","b":[-79.8,45.0,-57.1,62.6]},
      {"k":"s-US-OR","c":"US-OR","n":"Oregon","a":"United States of America","ac":"US","b":[-124.6,41.9,-116.5,46.3]}
    ])";
    ft::RegionIndex ri;
    std::string err;
    CHECK(ri.parse(index, err) && ri.size() == 5, "index parsed: %s", err.c_str());
    auto first = [&](const char* q) { auto h = ri.search(q); return h.empty() ? std::string("-") : h[0]->key; };
    CHECK(first("georgia") == "c-GEO", "a country before a state of the same name");
    CHECK(first("georgia, us") == "s-US-GA", "\"state, country\" narrows");
    CHECK(first("georgia, united") == "s-US-GA", "by the country's name too");
    CHECK(first("quebec") == "s-CA-QC", "typed without the accent");
    CHECK(first("us-or") == "s-US-OR", "by code");
    CHECK(first("rego") == "s-US-OR", "a part of a name");
    CHECK(ri.search("").empty() && ri.search("zzz").empty(), "nothing for nothing");
    ex::Polygons p;
    CHECK(ft::polygons_of(R"({"type":"Feature","geometry":{"type":"MultiPolygon","coordinates":[[[[0,0],[1,0],[1,1],[0,0]]],[[[5,5],[6,5],[6,6],[5,5]]]]}})", p, err) && p.size() == 2,
          "a Feature's MultiPolygon: %s", err.c_str());
    CHECK(!ft::polygons_of(R"({"type":"Point","coordinates":[0,0]})", p, err), "a point is no area");
    const auto box = ft::cells_box({74u << 8 | 95, 75u << 8 | 96});
    double b[4];
    ex::bounds_of(box, b);
    CHECK(std::fabs(b[0] - ex::x_to_lon(74, 256)) < 1e-9 && std::fabs(b[2] - ex::x_to_lon(76, 256)) < 1e-9 &&
              std::fabs(b[3] - ex::y_to_lat(95, 256)) < 1e-9, "cells_box: the cells' corners");
}

/* Files for URLs: the fixture as "the network". */
class FileHttp : public ft::Http {
public:
    bool get(const std::string& url, std::string& body, std::string& err) override {
        std::ifstream in(url, std::ios::binary);
        if (!in) { err = url + ": missing"; return false; }
        std::ostringstream ss;
        ss << in.rdbuf();
        body = ss.str();
        return true;
    }
    std::unique_ptr<ex::Source> open(const std::string& url) override {
        return std::make_unique<ex::FileSource>(url);
    }
};

int file_read(void* ctx, uint64_t off, uint32_t len, uint8_t* dst) {
    auto* in = static_cast<std::ifstream*>(ctx);
    in->clear();
    in->seekg(static_cast<std::streamoff>(off));
    in->read(reinterpret_cast<char*>(dst), len);
    return in->gcount() == static_cast<std::streamsize>(len) ? 0 : -1;
}
void* big(size_t n) { return std::malloc(n); }
const maptile_alloc_t kMem = {big, nullptr, std::free};

/* Every tile of `ids` from both archives through mapcore, compared. */
int compare_tiles(const std::string& a_path, const std::string& b_path, const std::vector<uint64_t>& ids, int& in_b) {
    std::ifstream fa(a_path, std::ios::binary), fb(b_path, std::ios::binary);
    maparchive_t a{}, b{};
    if (maparchive_open(&a, file_read, &fa, &kMem) != PMT_OK || maparchive_open(&b, file_read, &fb, &kMem) != PMT_OK)
        return -1;
    maprender_t ra{}, rb{};
    maprender_init(&ra, 256, &kMem);
    maprender_init(&rb, 256, &kMem);
    int diff = 0;
    in_b = 0;
    for (uint64_t id : ids) {
        int z;
        uint32_t x, y;
        ex::id_to_zxy(id, z, x, y);
        const tile_id_t t{static_cast<uint8_t>(z), static_cast<int32_t>(x), static_cast<int32_t>(y)};
        uint32_t la = 0, lb = 0;
        const tile_state_t sa = maprender_fetch(&ra, &a, t, 0, &la);
        const tile_state_t sb = maprender_fetch(&rb, &b, t, 0, &lb);
        if (sb == TILE_READY) ++in_b;
        if (sa != sb || la != lb || (sa == TILE_READY && std::memcmp(ra.tile, rb.tile, la) != 0)) ++diff;
    }
    maprender_free(&ra);
    maprender_free(&rb);
    maparchive_close(&a);
    maparchive_close(&b);
    return diff;
}

void extracting(const char* fixture, const std::string& workdir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove_all(workdir, ec);
    ex::FileSource src(fixture);
    ex::Archive arch;
    std::string err;
    CHECK(ex::open_archive(src, arch, err), "open: %s", err.c_str());
    // the fixture's centre tile, 14/4823/6160, and a box a little inside
    // it and its east neighbour: z14 wants 2 x 1 and the ring, 4 x 3
    const double n = 16384;
    ft::Job job;
    job.name = "Test box";
    job.stem = ex::slug(job.name);
    job.polys = ex::box_polygon(ex::x_to_lon(4823.3, n), ex::y_to_lat(6160.7, n), ex::x_to_lon(4824.7, n),
                                ex::y_to_lat(6160.3, n));
    FileHttp http;
    ft::Fetch f;
    ft::PlanInfo info;
    CHECK(f.plan(http, fixture, job, info, nullptr, err), "plan: %s", err.c_str());
    // whole grid pieces: the box is inside one zoom-8 tile, 8/75/96
    CHECK(info.pieces == 1 && info.file_name.rfind("8-75-96_12-14_", 0) == 0, "planned %zu pieces from %s",
          info.pieces, info.file_name.c_str());
    CHECK(ft::grid_name(75, 96, "20261203") == "8-75-96_12-14_20261203.pmtiles", "a piece's name");
    std::vector<std::string> landed;
    size_t skipped = 9;
    uint64_t last = 0;
    CHECK(f.download(workdir, [&](uint64_t d, uint64_t) { last = d; return true; },
                     [&](const std::string& p) { landed.push_back(p); }, skipped, err),
          "download: %s", err.c_str());
    CHECK(landed.size() == 1 && skipped == 0, "one file landed (%zu), none skipped", landed.size());
    const std::string path = landed.empty() ? std::string() : landed[0];
    CHECK(path.find("/8/75/8-75-96_12-14_") != std::string::npos, "in its column's folder: %s", path.c_str());
    CHECK(fs::exists(path) && !fs::exists(path + ".part"), "written whole, no .part left");
    CHECK(last <= info.bytes && last > 0, "progress within the plan's bytes");

    // every zoom-14 tile of the piece, from both: identical -- the whole
    // piece, not only the box: its far tile, outside the box, is in it
    std::vector<uint64_t> want;
    for (uint32_t y = 96 * 64; y < 97 * 64; ++y)
        for (uint32_t x = 75 * 64; x < 76 * 64; ++x) want.push_back(ex::zxy_to_id(14, x, y));
    int in_b = 0;
    const int diff = compare_tiles(fixture, path, want, in_b);
    CHECK(diff == 0 && in_b >= 9, "%d of the piece's tiles differ (%d in it)", diff, in_b);
    ex::Archive cut;
    ex::FileSource cut_src(path);
    CHECK(ex::open_archive(cut_src, cut, err), "the piece opens: %s", err.c_str());
    CHECK(cut.h.min_zoom == 12 && cut.h.max_zoom == 14 && cut.meta.find("errant:extract") != std::string::npos &&
              cut.meta.find("Test box") == std::string::npos && cut.meta.find("made") == std::string::npos,
          "the piece's header; its metadata the source, no region, no time");

    // around here: the 2 x 2 block whose middle is nearest. The fixture's
    // tile is 14/4823/6160, in 8/75/96 at (0.36, 0.25) of it: the block
    // is 74-75 by 95-96
    {
        const auto c = ft::around_cells(ex::y_to_lat(6160.5, n), ex::x_to_lon(4823.5, n));
        CHECK(c.size() == 4 && c[0] == (74u << 8 | 95) && c[3] == (75u << 8 | 96), "around: 74-75 x 95-96");
        const auto e = ft::around_cells(0, 179.99);
        CHECK(e.size() == 4 && (e[0] >> 8) == 0 && (e[3] >> 8) == 255, "around, at the antimeridian: 255 and 0");
    }

    // again, a second later: the same file, kept, nothing fetched
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    ft::Fetch g;
    CHECK(g.plan(http, fixture, job, info, nullptr, err), "plan again: %s", err.c_str());
    size_t again = 0;
    CHECK(g.download(workdir, nullptr, nullptr, again, err) && again == 1, "a finished piece is kept");

    // a cancel leaves no .pmtiles and no .part
    fs::remove(path, ec);
    ft::Fetch h;
    CHECK(h.plan(http, fixture, job, info, nullptr, err), "plan a third time");
    size_t cancel_skipped = 0;
    CHECK(!h.download(workdir, [](uint64_t, uint64_t) { return false; }, nullptr, cancel_skipped, err) &&
              err == "cancelled",
          "cancelled: %s", err.c_str());
    CHECK(!fs::exists(path) && !fs::exists(path + ".part"), "a cancel leaves nothing behind");
}

/* A name's letters lose their marks; what the font has no letter for is
 * one '?' a character. Drawn, so that it is what the map shows. */
void lettering() {
    auto same = [](const char* a, const char* b) {
        std::vector<uint16_t> pa(200 * 10), pb(200 * 10);
        canvas_t ca{pa.data(), 200, 10}, cb{pb.data(), 200, 10};
        draw_text(&ca, 1, 1, a, 1, 0xffff);
        draw_text(&cb, 1, 1, b, 1, 0xffff);
        return pa == pb && text_w(a, 1) == text_w(b, 1);
    };
    CHECK(same("Orl\xc3\xa9" "ans", "Orleans"), "e acute");
    CHECK(same("\xc3\x89vry", "Evry"), "a capital stays one");
    CHECK(same("\xc5\x81\xc3\xb3" "d\xc5\xba", "Lodz"), "Polish");
    CHECK(same("Malm\xc3\xb6", "Malmo"), "o umlaut");
    CHECK(same("3 \xc3\x97 4", "3 ? 4"), "a sign that is no letter");
    CHECK(same("\xe6\x9d\xb1\xe4\xba\xac", "??"), "one mark a character");
    CHECK(same("a\xc3", "a?"), "cut short");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fprintf(stderr, "usage: errant_map_check OUT.ppm ARCHIVE.pmtiles WORKDIR\n");
        return 2;
    }
    lettering();
    ids();
    covering();
    naming();
    regions();
    extracting(argv[2], argv[3]);
    errant::MapEngine engine;
    CHECK(engine.add_path(argv[2]) == 1, "archive %s not opened", argv[2]);
    double lat = 0, lon = 0;
    CHECK(engine.archives_centre(lat, lon), "no centre");
    engine.follow(lat, lon);
    CHECK(engine.placed(), "not placed");
    engine.render_all();
    CHECK(engine.pending() == 0, "%d tiles left", engine.pending());

    errant::Marker m;
    m.show = true;
    m.fine = true;
    m.lat = lat;
    m.lon = lon;
    std::vector<uint16_t> day(kW * kH), night(kW * kH);
    engine.compose(day.data(), kW, kH, 14, m);
    CHECK(distinct(day) > 4, "a flat frame: %d colours", distinct(day));
    CHECK(day[(kH / 2) * kW + kW / 2] == RGB(30, 120, 230), "no blue marker at the centre");

    engine.set_dark(true);
    engine.render_all();
    engine.compose(night.data(), kW, kH, 14, m);
    CHECK(night != day, "the night palette changed nothing");

    {
        // the same archive as a grid piece in its folder (0075): listed by
        // name, opened when drawn, the same frame
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path root = fs::path(argv[3]) / "grid";
        fs::remove_all(root, ec);
        fs::create_directories(root / "8" / "75", ec);
        fs::copy_file(argv[2], root / "8" / "75" / "8-75-96_14_20261203.pmtiles", ec);
        fs::copy_file(argv[2], root / "8" / "75" / "8-75-96_14_20261101.pmtiles", ec);   // older: ignored
        errant::MapEngine grid;
        CHECK(grid.add_path(root.string()) == 2 && grid.archive_count() == 1, "one grid piece listed (%d)",
              grid.archive_count());
        double glat = 0, glon = 0;
        CHECK(grid.archives_centre(glat, glon), "a piece's centre");
        grid.follow(lat, lon);
        grid.render_all();
        std::vector<uint16_t> from_grid(kW * kH);
        grid.compose(from_grid.data(), kW, kH, 14, m);
        CHECK(from_grid == day, "the grid piece draws the same frame");
    }

    CHECK(write_ppm(argv[1], day), "could not write %s", argv[1]);
    std::printf("%s: %s\n", argv[1], failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}
