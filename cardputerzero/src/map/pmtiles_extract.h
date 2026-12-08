/*
 * pmtiles_extract.h -- an area cut out of a PMTiles v3 archive read in
 * byte ranges, into a new archive: web/index.html's extract core, the
 * page's own functions in C++, so the CardputerZero downloads maps itself
 * rather than needing a browser with File System Access or Web Serial.
 *
 * Kept in step with the page's names (zxyToId -> zxy_to_id, cover,
 * wantedIds -> wanted_ids, collectTiles, writeArchive, ...), and checked
 * with the page's own test cases (m5tab5/test/webextracttest.js) by
 * tools/errant_map_check.cpp. One difference: the page splits a FAT32
 * card's files under 4 GB (planFiles); the CardputerZero's card is ext4,
 * so this writes one file, as the page's exFAT choice does.
 *
 * No networking here: a Source reads byte ranges, from a file in the
 * tests and over HTTP on the device (src/net/http_client.h).
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace errant::extract {

// src: the PMTiles v3 specification: a 127-byte header, and a root
// directory that fits in the first 16 KiB together with it.
constexpr uint32_t kHeaderLen = 127;
constexpr uint32_t kRootMax = 16384;
constexpr uint8_t kCompressNone = 1;
constexpr uint8_t kCompressGzip = 2;

/* src: web/index.html MAX_TILES is 25e6 for a browser; the CM0 has 512 MB
 * and each tile here costs about 28 bytes in the plan and the wanted list,
 * so 4e6 (about 110 MB) -- a large state at z6-14. Past it, say so: a
 * country is for m5tab5/tools/plan_extracts.py on a PC. */
constexpr size_t kMaxTiles = 4000000;

struct Header {
    uint64_t root_off{0}, root_len{0}, meta_off{0}, meta_len{0};
    uint64_t leaf_off{0}, leaf_len{0}, data_off{0}, data_len{0};
    uint64_t addressed{0}, entries{0}, contents{0};
    uint8_t clustered{0}, internal{0}, tile_comp{0}, tile_type{0};
    uint8_t min_zoom{0}, max_zoom{0};
    double min_lon{0}, min_lat{0}, max_lon{0}, max_lat{0};
    uint8_t center_zoom{0};
    double center_lon{0}, center_lat{0};
};

bool parse_header(const uint8_t* b, size_t n, Header& h, std::string& err);
std::vector<uint8_t> write_header(const Header& h);

/* A directory: parallel arrays, entries sorted by tile id. */
struct Dir {
    std::vector<uint64_t> ids, runs, lens, offs;
};

bool parse_dir(const std::vector<uint8_t>& raw, Dir& d, std::string& err);
std::vector<uint8_t> serialize_dir(const Dir& d, size_t a, size_t b);

bool gzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);
bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);

/* The PMTiles Hilbert numbering (go-pmtiles ZxyToID). */
uint64_t zxy_to_id(int z, uint32_t x, uint32_t y);
void id_to_zxy(uint64_t id, int& z, uint32_t& x, uint32_t& y);

/* Geography: GeoJSON's nesting, lon/lat pairs. */
using Ring = std::vector<std::pair<double, double>>;
using Polygon = std::vector<Ring>;
using Polygons = std::vector<Polygon>;

double lon_to_x(double lon, double n);
double lat_to_y(double lat, double n);
double x_to_lon(double x, double n);
double y_to_lat(double y, double n);
Polygons box_polygon(double w, double s, double e, double n);
bool bounds_of(const Polygons& p, double b[4]);
/* The largest part and the parts whose box comes within `near` degrees
 * of its box (plan_extracts.py mainland()). */
Polygons mainland(const Polygons& p, double near = 2.0);

/* The tiles at z the outline touches and one ring round them: rows of
 * inclusive [x0, x1] spans. */
struct Row {
    uint32_t y;
    std::vector<std::pair<uint32_t, uint32_t>> spans;
};
std::vector<Row> cover(const Polygons& p, int z);
size_t count_cover(const std::vector<Row>& c);

/* Every wanted tile id, min_zoom..max_zoom, sorted; empty with err set
 * past kMaxTiles. */
std::vector<uint64_t> wanted_ids(const Polygons& p, int min_zoom, int max_zoom, std::string& err);

/* Byte ranges of an archive. */
class Source {
public:
    virtual ~Source() = default;
    /* `len` bytes at `off`; fewer only with allow_short (the first read
     * of a small archive). False with err on failure or cancel. */
    virtual bool read(uint64_t off, uint64_t len, std::vector<uint8_t>& out, bool allow_short,
                      std::string& err) = 0;
    virtual std::string url() const = 0;
};

class FileSource : public Source {
public:
    explicit FileSource(std::string path) : path_(std::move(path)) {}
    bool read(uint64_t off, uint64_t len, std::vector<uint8_t>& out, bool allow_short,
              std::string& err) override;
    std::string url() const override { return path_; }

private:
    std::string path_;
};

struct Archive {
    Header h;
    Dir root;
    std::string meta;           /* the metadata JSON, as text; "{}" if none */
};

bool open_archive(Source& src, Archive& a, std::string& err);

/* Progress: done and total in the step's own units; return false to
 * cancel (the step then fails with err "cancelled"). */
using Progress = std::function<bool(uint64_t done, uint64_t total)>;

/* The tiles of `a` whose ids are in `want`, sorted by id, offsets
 * relative to its tile data. */
struct Tiles {
    std::vector<uint64_t> ids, offs;
    std::vector<uint32_t> lens;
    uint64_t dir_bytes{0};
};
bool collect_tiles(Source& src, const Archive& a, const std::vector<uint64_t>& want, Tiles& t,
                   const Progress& progress, std::string& err);

/* The one file: its size and its header box (the page's planFiles()
 * with no size target). */
struct Plan {
    size_t tiles{0};
    uint64_t bytes{0};          /* estimate before the directories are built */
    double bounds[4]{0, 0, 0, 0};
};
Plan plan_file(const Tiles& t, int max_zoom);

struct WriteResult {
    uint64_t bytes{0};
    bool skipped{false};        /* already there at exactly this size */
};

/* The archive to `path`, through `path`.part renamed at the end, so a
 * cancelled or failed download never leaves a part-written .pmtiles. A
 * file already at `path` with exactly the size this one would be is a
 * finished earlier download, kept, and nothing fetched (the page's 0056).
 * `extra_meta` is one JSON member, "key": {...}, added to the source's
 * metadata. */
bool write_archive(Source& src, const Archive& a, const Tiles& t, const Plan& plan, int min_zoom,
                   int max_zoom, const std::string& extra_meta, const std::string& path,
                   const Progress& progress, WriteResult& result, std::string& err);

/* YYYYMMDD of the map data: the OpenStreetMap replication time Protomaps
 * builds write into their metadata, else a daily build's name, else "". */
std::string data_date(const std::string& meta, const std::string& url);

/* Lower case, Latin letters with their accents taken off (U+00C0 to
 * U+024F; the page uses Unicode NFD), anything else kept as it is: for
 * matching what was typed on a Cardputer's keyboard against a name. */
std::string fold(const std::string& s);

/* A file-name stem from a region's name: fold()ed, ASCII letters and
 * digits, the rest '-' (the page's slug()). */
std::string slug(const std::string& s);

/* How long to wait before asking again: a 429 or 503's Retry-After,
 * seconds or an HTTP date, else 1, 2, 4 s; never over five minutes
 * (the page's retryAfterMs). `now` in seconds since the epoch. */
constexpr int64_t kRetryMaxMs = 300000;
int64_t retry_after_ms(const std::string& header, int attempt, int64_t now);

} // namespace errant::extract
