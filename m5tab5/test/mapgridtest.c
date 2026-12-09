/*
 * mapgridtest.c -- main/mapgrid.c (0075): pieces' names read and made,
 * the newest piece for a tile kept, a tile found in its piece, the
 * pieces opened from their column folders, the oldest closed past
 * MAPGRID_OPEN, and mapset.c asking the grid first.
 *
 * SPDX-License-Identifier: MIT
 */
#define _FILE_OFFSET_BITS 64
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mapgrid.h"
#include "mapset.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int file_read(void *ctx, uint64_t off, uint32_t len, uint8_t *dst)
{
    if (fseeko(ctx, (off_t)off, SEEK_SET) != 0) return -1;
    return fread(dst, 1, len, ctx) == len ? 0 : -1;
}
static void *big(size_t n) { return malloc(n); }
static const maptile_alloc_t MEM = { big, NULL, free };

/* Every piece is the fixture, whatever its name; the paths asked for are
 * kept to check. */
static char asked[16][64];
static int n_asked, n_open;
static void *open_fixture(void *ctx, uint8_t vol, const char *path)
{
    (void)ctx; (void)vol;
    if (n_asked < 16) snprintf(asked[n_asked], sizeof(asked[0]), "%s", path);
    n_asked++;
    FILE *f = fopen("fixture.pmtiles", "rb");
    if (f) n_open++;
    return f;
}
static void close_fixture(void *ctx, void *f) { (void)ctx; fclose(f); n_open--; }

/* src: tilesrctest.c PX. */
#define PX  256

int main(void)
{
    printf("names\n");
    {
        uint32_t x, y, z, d;
        CHECK(mapgrid_parse_name("8-41-89_12-14_20261203.pmtiles", &x, &y, &z, &d) &&
              x == 41 && y == 89 && z == ((1u << 12) | (1u << 14)) && d == 20261203, "the usual piece");
        CHECK(mapgrid_parse_name("8-0-255_14_20261203.pmtiles", &x, &y, &z, &d) && y == 255 && z == 1u << 14, "one zoom");
        static const char *no[] = {
            "us-or_z6-14_20261203_00.pmtiles",  /* a banded one */
            "7-41-89_12-14_20261203.pmtiles",   /* not zoom 8 */
            "8-256-1_12-14_20261203.pmtiles",   /* past the grid */
            "8-41-89_6-14_20261203.pmtiles",    /* a zoom under 8 */
            "8-41-89_12-14_2026120.pmtiles",    /* seven digits */
            "8-41-89_12-14_20261303.pmtiles",   /* month 13 */
            "8-41-89_12-14_20261203.pmtiles.part",
            "8-41-89__20261203.pmtiles",
        };
        for (size_t i = 0; i < sizeof(no) / sizeof(no[0]); i++)
            CHECK(!mapgrid_parse_name(no[i], &x, &y, &z, &d), "%s read as a piece", no[i]);
        char b[64];
        mapgrid_format_name(b, sizeof(b), 41, 89, (1u << 12) | (1u << 14), 20261203);
        CHECK(!strcmp(b, "8-41-89_12-14_20261203.pmtiles"), "made %s", b);
        mapgrid_format_path(b, sizeof(b), 41, 89, (1u << 12) | (1u << 14), 20261203);
        CHECK(!strcmp(b, "8/41/8-41-89_12-14_20261203.pmtiles"), "path %s", b);
        /* the longest name, and FAT32's four entries for it: 13 characters
         * a long-name entry, so 3, and the short name */
        mapgrid_format_name(b, sizeof(b), 255, 255, (1u << 12) | (1u << 14), 20261203);
        CHECK(strlen(b) <= 39, "%s: %zu characters, over three entries", b, strlen(b));
    }

    printf("the table: newest kept, a tile found\n");
    static mapgrid_t g;
    const mapgrid_io_t io = { open_fixture, close_fixture, file_read, MEM, NULL };
    mapgrid_init(&g, &io);
    CHECK(!mapgrid_add_name(&g, 0, "world.pmtiles", false), "an ordinary archive is not a piece");
    CHECK(mapgrid_add_name(&g, 0, "8-75-96_14_20261101.pmtiles", false), "add");
    CHECK(mapgrid_add_name(&g, 0, "8-75-96_14_20261203.pmtiles", false), "add a newer");
    CHECK(mapgrid_add_name(&g, 0, "8-75-96_14_20261001.pmtiles", false), "add an older");
    CHECK(g.n == 1 && g.cell[0].date == 20261203, "one cell, the newest (%d, %u)", g.n, (unsigned)g.cell[0].date);
    /* src: make_fixture.py: 14/4823/6160 and round it, in 8/75/96 */
    CHECK(mapgrid_covers(&g, 14, 4823, 6160), "the fixture's tile");
    CHECK(!mapgrid_covers(&g, 12, 4823 >> 2, 6160 >> 2), "zoom 12: not in this piece");
    CHECK(!mapgrid_covers(&g, 14, 4823 + 64, 6160), "the next piece east: none");
    CHECK(!mapgrid_covers(&g, 6, 75 >> 2, 96 >> 2), "under zoom 8: never");
    maparchive_t *a = mapgrid_archive(&g, 14, 4823, 6160);
    CHECK(a && n_asked == 1 && !strcmp(asked[0], "8/75/8-75-96_14_20261203.pmtiles"), "opened %s",
          n_asked ? asked[0] : "nothing");
    CHECK(mapgrid_archive(&g, 14, 4824, 6161) == a && n_asked == 1, "the same piece, not opened again");

    printf("the oldest closed past MAPGRID_OPEN\n");
    for (int i = 1; i <= MAPGRID_OPEN; i++) {
        char name[48];
        snprintf(name, sizeof(name), "8-%d-96_14_20261203.pmtiles", 75 + i);
        mapgrid_add_name(&g, 0, name, false);
    }
    for (int i = 1; i <= MAPGRID_OPEN; i++)
        CHECK(mapgrid_archive(&g, 14, (uint32_t)(75 + i) * 64, 96 * 64) != NULL, "piece %d opens", i);
    CHECK(n_open == MAPGRID_OPEN, "%d open, not %d", n_open, MAPGRID_OPEN);
    const int before = n_asked;
    mapgrid_archive(&g, 14, 4823, 6160);                 /* the first: closed, so opened again */
    CHECK(n_asked == before + 1 && n_open == MAPGRID_OPEN, "the least recently used went");

    printf("a piece found flat, opened by its name alone\n");
    {
        static mapgrid_t f;
        mapgrid_init(&f, &io);
        CHECK(mapgrid_add_name(&f, 0, "8-75-96_14_20261203.pmtiles", true), "flat");
        const int k = n_asked;
        CHECK(mapgrid_archive(&f, 14, 4823, 6160) != NULL && !strcmp(asked[k < 16 ? k : 15], "8-75-96_14_20261203.pmtiles"),
              "opened %s", k < 16 ? asked[k] : "?");
        mapgrid_reset(&f);
    }

    printf("mapset: the grid first\n");
    {
        mapset_t s = { 0 };
        s.grid = &g;
        CHECK(mapset_count(&s) == g.n && mapset_covers_any(&s, 14, 4823, 6160), "counted, covered");
        maprender_t r;
        CHECK(maprender_init(&r, PX, &MEM) == 0, "render");
        uint32_t len = 0;
        const tile_id_t id = { 14, 4823, 6160 };
        CHECK(mapset_fetch(&s, &r, id, 0, &len) == TILE_READY && len > 0, "the tile, from the piece");
        double lat, lon;
        CHECK(mapset_centre(&s, &lat, &lon) && lat > 0, "a centre from the pieces alone");
        maprender_free(&r);
    }
    mapgrid_reset(&g);
    CHECK(n_open == 0 && g.n == 0, "reset closes every piece");

    printf("mapgridtest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
