/*
 * errant_map_check.cpp -- the map engine on m5tab5/test/fixture.pmtiles,
 * with no LVGL, display, keyboard or receiver: one 320 x 110 frame (the
 * map between the title and nav bars) with a fine fix at the archive's
 * middle, written as a PPM and checked -- the map drew something, and the
 * marker is blue at the centre. Then the night palette, which must differ.
 *
 *   errant_map_check OUT.ppm ARCHIVE.pmtiles
 *
 * SPDX-License-Identifier: MIT
 */
#include "map_engine.h"

#include <cstdio>
#include <vector>

#include "draw.h"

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

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: errant_map_check OUT.ppm ARCHIVE.pmtiles\n");
        return 2;
    }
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

    CHECK(write_ppm(argv[1], day), "could not write %s", argv[1]);
    std::printf("%s: %s\n", argv[1], failures ? "FAILED" : "ok");
    return failures ? 1 : 0;
}
