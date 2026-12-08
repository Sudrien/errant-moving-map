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

#include <memory>
#include <string>
#include <vector>

namespace errant::fetch {

/* src: web/index.html SRC_DEFAULT, the Source Cooperative mirror of the
 * newest Protomaps build, which allows range requests from anywhere. */
constexpr const char* kDefaultSource = "https://data.source.coop/protomaps/openstreetmap/v4.pmtiles";
/* The maps page, whose regions/ this reads (README.md: the easy way). */
constexpr const char* kDefaultRegions = "https://sudrien.github.io/errant-moving-map-for-m5tab5/regions/";

/* src: web/index.html's recommended zoom choice, "6-14: the map, the soft
 * overview, town and region names" -- what the map reads (README, Maps). */
constexpr int kMinZoom = 6;
constexpr int kMaxZoom = 14;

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

/* A square `km` across centred on lat, lon. */
extract::Polygons around(double lat, double lon, double km);

/* What one download is: the area, and how its file is named. */
struct Job {
    std::string name;           /* for the screen and the metadata */
    std::string code;
    std::string stem;           /* the file name's start: a slug */
    extract::Polygons polys;
};

/* What a plan found, for the screen before anything big is fetched. */
struct PlanInfo {
    std::string file_name;      /* <stem>_z6-14_<date>.pmtiles */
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
    bool download(const std::string& out_dir, const extract::Progress& progress, std::string& path,
                  bool& skipped, std::string& err);

private:
    std::unique_ptr<extract::Source> src_;
    extract::Archive arch_;
    extract::Tiles tiles_;
    extract::Plan plan_;
    Job job_;
    PlanInfo info_;
};

/* "1.2 GB", as the page's fmtBytes(). */
std::string fmt_bytes(uint64_t v);

} // namespace errant::fetch
