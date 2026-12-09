/*
 * mapgrid.h -- maps kept as a grid of pieces, one per zoom-8 tile, found
 * by name rather than by opening every file (0075).
 *
 * A piece holds the zoom-12 and zoom-14 tiles under one zoom-8 tile: the
 * map is drawn at 14, and 12 is the soft overview and the town names
 * (README, Maps). It is named for that tile, the zooms it holds, and the
 * date of the map data:
 *
 *     8-41-89_12-14_20261203.pmtiles
 *
 * z-x-y of the zoom-8 tile; the zooms held, each one, '-' between; the
 * data's YYYYMMDD. It lives in a folder for its column, 8/<x>/, under
 * the maps folder or a card's root:
 *
 *     8/41/8-41-89_12-14_20261203.pmtiles
 *
 * FAT32 allows 65,534 entries in a folder, and a name this long takes
 * four (three of 13 characters, and the short name), so one folder holds
 * some 16,000 -- and the world is 65,536 pieces. By column: 256 folders
 * in 8/, and at most 256 pieces in each (512 with two dates each). A
 * piece in the folder itself, as a browser's downloads come, is found as
 * well; for a few hundred that is fine. A tile at z >= 8 is in piece (x >> (z-8), y >> (z-8))
 * if that piece holds z: one table lookup, no header read. Two pieces for
 * one tile: the newer date wins and the other is ignored.
 *
 * The table lists every piece found; only a few are open at once, the
 * most recently used, each with a small directory buffer -- a piece's
 * directory is some KB. Opening and closing files is the caller's, so
 * this stays free of ESP-IDF and of the CardputerZero's C++.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "maptile.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAPGRID_Z       (8)
/* Pieces known: Michigan's box is 56; this is some dozens of states. */
#define MAPGRID_CELLS   (2048)
/* Pieces open at once: the screen and its edges, at most four, and the
 * overview's one. */
#define MAPGRID_OPEN    (6)
/* A piece's directory buffer to start with; it grows if one needs more. */
#define MAPGRID_DIR_CAP (32u * 1024u)

typedef struct {
    uint16_t key;       /* x << 8 | y, of the zoom-8 tile */
    uint8_t  vol;       /* the caller's: which folder or card it is on */
    uint8_t  flat;      /* 1: in the folder itself, not in 8/<x>/ */
    uint32_t zooms;     /* bit z set: holds zoom z */
    uint32_t date;      /* YYYYMMDD; 0 for none */
} mapgrid_cell_t;

typedef struct {
    /* A file opened for reading by its path under volume `vol`'s maps
     * folder, "8/41/8-41-89_12-14_20261203.pmtiles"; NULL if not. */
    void *(*open)(void *ctx, uint8_t vol, const char *path);
    void  (*close)(void *ctx, void *file);
    pmt_read_fn read;           /* read(file, off, len, dst) */
    maptile_alloc_t mem;
    void *ctx;
} mapgrid_io_t;

typedef struct mapgrid {
    mapgrid_io_t   io;
    mapgrid_cell_t cell[MAPGRID_CELLS];     /* sorted by key */
    int            n;
    struct {
        maparchive_t arc;
        void        *file;
        int          cell;      /* index into cell[]; -1 free */
        uint32_t     used;      /* for least recently used */
    } open[MAPGRID_OPEN];
    uint32_t       tick;
} mapgrid_t;

/* A name's parts, if it is a piece's: true, and x, y, zooms, date set. */
bool mapgrid_parse_name(const char *name, uint32_t *x, uint32_t *y,
                        uint32_t *zooms, uint32_t *date);

/* A piece's name into buf (at least 48 bytes): "8-x-y_12-14_date.pmtiles". */
void mapgrid_format_name(char *buf, int cap, uint32_t x, uint32_t y,
                         uint32_t zooms, uint32_t date);

/* Its path under the maps folder: "8/x/" and the name. */
void mapgrid_format_path(char *buf, int cap, uint32_t x, uint32_t y,
                         uint32_t zooms, uint32_t date);

/* Empty, with io for opening pieces. */
void mapgrid_init(mapgrid_t *g, const mapgrid_io_t *io);

/* Close every open piece and forget the table, for a rescan. */
void mapgrid_reset(mapgrid_t *g);

/* A file found in a listing, in 8/<x>/ or (flat) in the folder itself:
 * true if its name is a piece's (kept if it is the newest for its tile,
 * or the table is full), false otherwise, for the caller to open as an
 * ordinary archive. */
bool mapgrid_add_name(mapgrid_t *g, uint8_t vol, const char *name, bool flat);

/* The piece holding z/x/y, open, or NULL: none, or it would not open. */
maparchive_t *mapgrid_archive(mapgrid_t *g, uint8_t z, uint32_t x, uint32_t y);

/* Whether a piece holds z/x/y, without opening it. */
bool mapgrid_covers(const mapgrid_t *g, uint8_t z, uint32_t x, uint32_t y);

#ifdef __cplusplus
}
#endif
