/*
 * mapset.h -- every .pmtiles on the card, and which one holds a tile.
 *
 * original/netsource.cpp's "local archives": a set rather than a single
 * file, because FAT32 caps a file at 4 GiB and a useful map is larger,
 * so plan-extracts.py splits it into bands by zoom and longitude. Each
 * archive's header says which zooms and which box it holds, so a tile is
 * asked of the archives that cover it, newest first, until one has it
 * (0053). "Newest" is the date in the file's name -- 20261203.pmtiles,
 * us-or_z6-14_20261203_00.pmtiles -- and a file with none is older than
 * any that has one, so an undated world sits behind dated states.
 *
 * Free of ESP-IDF; the archives are opened by the caller.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mapgrid.h"
#include "maptile.h"

#ifdef __cplusplus
extern "C" {
#endif

/* src: original/netsource.cpp LOCAL_ARCHIVE_MAX. */
#define MAPSET_MAX  (16)

typedef struct {
    maparchive_t *arc[MAPSET_MAX];
    uint32_t      date[MAPSET_MAX];   /* arc[i]'s, YYYYMMDD; 0 for none */
    int           n;
    mapgrid_t    *grid;     /* pieces by zoom-8 tile, asked first; NULL for none */
} mapset_t;

/* Add an opened archive, undated: after every dated one. False when the
 * set is full. */
bool mapset_add(mapset_t *s, maparchive_t *a);

/* Add an opened archive dated YYYYMMDD (0: none), before every archive
 * older than it and after those as new or newer, so archives of one
 * date keep the order they were added in. False when the set is full. */
bool mapset_add_dated(mapset_t *s, maparchive_t *a, uint32_t date);

/* The date in a file name, YYYYMMDD, or 0 for none: the last run of
 * exactly eight digits that is a date (month 01-12, day 01-31), digits
 * on neither side. "us-or_z6-14_20261203_00.pmtiles" is 20261203. */
uint32_t mapset_name_date(const char *name);

/* Whether archive `a`'s header covers z/x/y: z within its zooms, and the
 * tile's box overlapping its bounds. */
bool mapset_covers(const maparchive_t *a, uint8_t z, uint32_t x, uint32_t y);

/*
 * Draw tile `id` from the first covering archive that has it. TILE_NODATA
 * if none does; TILE_ERROR only if every archive that was asked failed
 * and none simply lacked it.
 */
tile_state_t mapset_render(mapset_t *s, maprender_t *r, tile_id_t id,
                           uint16_t *px, int split);

/*
 * mapset_render()'s fetch alone: the compressed payload of tile `id`
 * from the first covering archive that has it, into r->tile, *len set.
 * Same results as mapset_render(), without drawing.
 */
tile_state_t mapset_fetch(mapset_t *s, maprender_t *r, tile_id_t id,
                          int split, uint32_t *len);

/* Archives and grid pieces, together: 0 means no maps at all. */
int mapset_count(const mapset_t *s);

/* Whether any archive's header covers z/x/y. */
bool mapset_covers_any(const mapset_t *s, uint8_t z, uint32_t x, uint32_t y);

/* Where to look before there is a fix: the first (newest) archive's centre,
 * from its header. False with no archives. */
bool mapset_centre(const mapset_t *s, double *lat, double *lon);

#ifdef __cplusplus
}
#endif
