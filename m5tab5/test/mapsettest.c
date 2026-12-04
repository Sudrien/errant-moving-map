/*
 * mapsettest.c -- main/mapset.c's order (0053): archives asked newest
 * first by the date in their file names, an undated one after every
 * dated one, and ties in the order added; and the dates read from names.
 *
 * SPDX-License-Identifier: MIT
 */
#define _FILE_OFFSET_BITS 64
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mapset.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { FILE *f; int reads; } src_t;
static int file_read(void *ctx, uint64_t off, uint32_t len, uint8_t *dst)
{
    src_t *s = ctx;
    s->reads++;
    if (fseeko(s->f, (off_t)off, SEEK_SET) != 0) return -1;
    return fread(dst, 1, len, s->f) == len ? 0 : -1;
}
static void *big(size_t n) { return malloc(n); }
static const maptile_alloc_t MEM = { big, NULL, free };

/* src: tilesrctest.c PX, the render scratch's size. */
#define PX  256

int main(void)
{
    printf("dates in names\n");
    {
        static const struct { const char *name; uint32_t date; } t[] = {
            { "20261203.pmtiles", 20261203 },
            { "us-or_z6-14_20261203.pmtiles", 20261203 },
            { "us-or_z6-14_20261203_00.pmtiles", 20261203 },
            { "us-or_z14_00.pmtiles", 0 },                 /* plan_extracts.py's */
            { "world.pmtiles", 0 },
            { "planet_z6.pmtiles", 0 },
            { "a20261203.pmtiles", 20261203 },             /* letters may touch it */
            { "x_202612031.pmtiles", 0 },                  /* nine digits */
            { "x_2026120.pmtiles", 0 },                    /* seven */
            { "x_20261301.pmtiles", 0 },                   /* month 13 */
            { "x_20261200.pmtiles", 0 },                   /* day 0 */
            { "20250101_x_20261203.pmtiles", 20261203 },   /* the last one */
            { "20261203_x_20261340.pmtiles", 20261203 },   /* the last that is a date */
            { "", 0 },
        };
        for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++)
            CHECK(mapset_name_date(t[i].name) == t[i].date, "%s: %u, not %u",
                  t[i].name, (unsigned)mapset_name_date(t[i].name), (unsigned)t[i].date);
    }

    printf("newest first, undated last, ties as added\n");
    {
        maparchive_t a[8];
        mapset_t s = { 0 };
        mapset_add_dated(&s, &a[0], 0);           /* an old world, first on the card */
        mapset_add_dated(&s, &a[1], 20261101);    /* Ohio */
        mapset_add_dated(&s, &a[2], 20261203);    /* Michigan, part 0 */
        mapset_add_dated(&s, &a[3], 20261203);    /* Michigan, part 1 */
        mapset_add(&s, &a[4]);                    /* undated, added later */
        mapset_add_dated(&s, &a[5], 20261120);    /* Indiana */
        const maparchive_t *want[] = { &a[2], &a[3], &a[5], &a[1], &a[0], &a[4] };
        CHECK(s.n == 6, "n %d", s.n);
        for (int i = 0; i < 6; i++)
            CHECK(s.arc[i] == want[i], "slot %d holds archive %d", i, (int)(s.arc[i] - a));
        for (int i = 1; i < s.n; i++)
            CHECK(s.date[i - 1] >= s.date[i], "dates out of order at %d", i);
    }

    printf("full\n");
    {
        maparchive_t a[MAPSET_MAX + 1];
        mapset_t s = { 0 };
        for (int i = 0; i < MAPSET_MAX; i++) CHECK(mapset_add_dated(&s, &a[i], (uint32_t)(20260101 + i)), "add %d", i);
        CHECK(!mapset_add_dated(&s, &a[MAPSET_MAX], 20991231), "a 17th is refused");
        CHECK(s.n == MAPSET_MAX && s.arc[0] == &a[MAPSET_MAX - 1], "and nothing moved for it");
    }

    printf("the newer archive answers: the fixture twice, a tile asked of both\n");
    {
        src_t o = { fopen("fixture.pmtiles", "rb"), 0 }, n = { fopen("fixture.pmtiles", "rb"), 0 };
        CHECK(o.f && n.f, "fixture.pmtiles");
        if (o.f && n.f) {
            maparchive_t older, newer;
            CHECK(maparchive_open(&older, file_read, &o, &MEM) == PMT_OK, "open older");
            CHECK(maparchive_open(&newer, file_read, &n, &MEM) == PMT_OK, "open newer");
            mapset_t s = { 0 };
            /* the undated one first, as a card's directory may list it */
            mapset_add_dated(&s, &older, mapset_name_date("world.pmtiles"));
            mapset_add_dated(&s, &newer, mapset_name_date("us-ny_z14_20261203.pmtiles"));
            CHECK(s.arc[0] == &newer && s.arc[1] == &older, "the dated one is asked first");
            maprender_t r;
            CHECK(maprender_init(&r, PX, &MEM) == 0, "render scratch");
            const int before = o.reads;
            uint32_t len = 0;
            const tile_id_t id = { .z = 14, .x = 4823, .y = 6160 };
            CHECK(mapset_fetch(&s, &r, id, 0, &len) == TILE_READY && len > 0, "the tile (len %u)", (unsigned)len);
            CHECK(o.reads == before, "the older archive was not read: %d reads", o.reads - before);
            maprender_free(&r);
            maparchive_close(&newer);
            maparchive_close(&older);
        }
        if (o.f) fclose(o.f);
        if (n.f) fclose(n.f);
    }

    printf("mapsettest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
