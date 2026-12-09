/*
 * map_fetch.h -- maps downloaded on the CardputerZero itself, the way the
 * maps page (web/index.html) cuts them: a country or state from the
 * page's published outlines, or a square around where the map is; read
 * from a Protomaps build in byte ranges and written into ~/maps.
 *
 * The region list is the page's own: index.json and one GeoJSON outline
 * per region, made by m5tab5/tools/web_regions.py from Natural Earth and
 * published with the page (regions/ beside it). Both are kept in a cache
 * directory once fetched, so the list can be searched offline later.
 *
 * No HTTP here: an Http does it -- libcurl on the device
 * (src/net/http_client.h), files in the tests.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "pmtiles_extract.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace errant::fetch {

/* src: web/index.html SRC_DEFAULT, the Source Cooperative mirror of the
 * newest Protomaps build, which allows range requests from anywhere. */
constexpr const char* kDefaultSource = "https://data.source.coop/protomaps/openstreetmap/v4.pmtiles";
/* The maps page, whose regions/ this reads (README.md: the easy way). */
constexpr const char* kDefaultRegions = "https://sudrien.github.io/errant-moving-map/regions/";

/* What the map reads (README, Maps), and no more: 14 the map, 12 the soft
 * overview and town names, 6 region and country names. 12 and 14 go
 * into grid pieces, one per zoom-8 tile (m5tab5/main/mapgrid.h); 6 into
 * one small file named for the area. */
constexpr int kNameZoom = 6;
constexpr int kOverviewZoom = 12;
constexpr int kMaxZoom = 14;
constexpr int kGridZoom = 8;

class Http {
public:
    virtual ~Http() = default;
    /* The whole body of a GET. */
    virtual bool get(const std::string& url, std::string& body, std::string& err) = 0;
    /* Range reads of one URL. */
    virtual std::unique_ptr<extract::Source> open(const std::string& url) = 0;
};

/* One entry of the page's index.json. */
struct Region {
    std::string key;            /* "k": the outline's file, <key>.json */
    std::string code;           /* "c": ISO or Natural Earth code */
    std::string name;           /* "n" */
    std::string country;        /* "a": for a state, its country */
    std::string country_code;   /* "ac" */
    double b[4]{0, 0, 0, 0};    /* "b": west, south, east, north */
    std::string folded, folded_code, folded_country;

    std::string label() const { return country.empty() ? name : name + ", " + country; }
};

class RegionIndex {
public:
    /* index.json from base_url, or from cache_dir when the network fails;
     * a good fetch is written to the cache. */
    bool load(Http& http, const std::string& base_url, const std::string& cache_dir, std::string& err);
    bool parse(const std::string& text, std::string& err);
    size_t size() const { return regions_.size(); }

    /* The page's search(): a code, then a name, then a start, then a part
     * of one; "state, country" narrows to a country; countries before
     * states, and the bigger place first on a tie. At most `max`. */
    std::vector<const Region*> search(const std::string& query, size_t max = 40) const;

private:
    std::vector<Region> regions_;
};

/* A region's outline: <base_url><key>.json, cached as the index is. */
bool load_outline(Http& http, const std::string& base_url, const std::string& cache_dir, const Region& r,
                  extract::Polygons& out, std::string& err);

/* GeoJSON's areas as polygons (the page's polygonsOf()). */
bool polygons_of(const std::string& geojson, extract::Polygons& out, std::string& err);

/* The 2 x 2 zoom-8 tiles nearest lat, lon, as x << 8 | y: the block
 * whose middle is closest, so the position is never near an edge of
 * the map just downloaded. */
std::vector<uint32_t> around_cells(double lat, double lon);

/* Those cells' box, as an outline: for the names file and the centre. */
extract::Polygons cells_box(const std::vector<uint32_t>& cells);

/* What one download is: the area, and how its file is named. */
struct Job {
    std::string name;           /* for the screen and the metadata */
    std::string code;
    std::string stem;           /* the file name's start: a slug */
    extract::Polygons polys;    /* the area, for its names (zoom 6) and its pieces */
    std::vector<uint32_t> cells; /* the pieces instead, x << 8 | y, when set */
};

/* What a plan found, for the screen before anything big is fetched. */
struct PlanInfo {
    std::string file_name;      /* the first piece's, 8-x-y_12-14_<date>.pmtiles */
    size_t pieces{0};           /* grid pieces, and the names file besides */
    size_t tiles{0};
    uint64_t bytes{0};
    std::string data_date;      /* YYYYMMDD, or "" */
};

/*
 * A download in two steps, as the page does it: plan() reads the build's
 * header and the directories the area needs (some MB for a state) and
 * says how big the file will be; download() fetches the tiles into
 * out_dir. One Fetch per job; both run on a worker thread, and stop with
 * err "cancelled" when progress returns false.
 */
class Fetch {
public:
    bool plan(Http& http, const std::string& source_url, const Job& job, PlanInfo& info,
              const extract::Progress& progress, std::string& err);
    /* Each file finished goes to on_file as it lands, so the map has it
     * at once; skipped counts those already there. */
    bool download(const std::string& out_dir, const extract::Progress& progress,
                  const std::function<void(const std::string&)>& on_file, size_t& skipped, std::string& err);

    /* One file to write. */
    struct Piece {
        std::string name;
        int min_zoom{0}, max_zoom{0};
        extract::Tiles tiles;
        extract::Plan plan;
    };
    const std::vector<Piece>& pieces() const { return pieces_; }

private:
    std::unique_ptr<extract::Source> src_;
    extract::Archive arch_;
    std::vector<Piece> pieces_;
    Job job_;
    PlanInfo info_;
};

/* Every zoom-12 and zoom-14 tile id under the zoom-8 tiles an area
 * touches, sorted: whole pieces, so a piece is the same file whichever
 * area brought it, and the next area's download does not cut it down. */
std::vector<uint64_t> grid_ids(const extract::Polygons& p, std::string& err);
std::vector<uint64_t> grid_ids(std::vector<uint32_t> cells, std::string& err);

/* A grid piece's name: "8-41-89_12-14_20261203.pmtiles". */
std::string grid_name(uint32_t x, uint32_t y, const std::string& date);

/* "1.2 GB", as the page's fmtBytes(). */
std::string fmt_bytes(uint64_t v);

} // namespace errant::fetch
