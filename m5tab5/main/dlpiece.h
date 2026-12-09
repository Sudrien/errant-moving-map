/*
 * dlpiece.h -- a grid piece cut from a remote PMTiles build, on the
 * device (u-errant-0019): the Tab5's own "around here" download, as the
 * CardputerZero's (cardputerzero/src/map/map_fetch.cpp) and the maps
 * page's (web/index.html planPieces()) cut them.
 *
 * A piece is one zoom-8 tile's zoom-12 and zoom-14 tiles (mapgrid.h).
 * Under the Hilbert numbering a zoom-8 tile's descendants at one zoom are
 * one run of tile ids, 4^(z-8) long, so a piece is two id ranges: the
 * directories are walked for those ranges alone, and the tile data,
 * clustered in id order, comes in a few long reads rather than one a
 * tile. Repeated tiles (sea, empty land) are kept once, as the source
 * keeps them.
 *
 * What is written is a PMTiles v3 archive the map's own reader opens:
 * the source's tile type and compression, directories uncompressed (no
 * encoder on the device; the reader takes PMT_COMPRESS_NONE), leaves when
 * the root would not fit in the first 16 KiB, "{}" for metadata.
 *
 * Free of ESP-IDF: reads through a callback, writes to a FILE. Tested on
 * the host (test/dlpiecetest.c) against an archive made with leaves,
 * runs and repeats, every tile read back through mapcore.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DLPIECE_Z       (8)

/* Bytes at off, len of them, into dst; 0 or -1. */
typedef int (*dlpiece_read_fn)(void *ctx, uint64_t off, uint32_t len, uint8_t *dst);
/* Done of total bytes of tile data; false to stop (the piece then fails,
 * "cancelled"). */
typedef bool (*dlpiece_progress_fn)(void *ctx, uint64_t done, uint64_t total);

/* An open source: its header and root directory, read once for every
 * piece cut from it. */
typedef struct {
    dlpiece_read_fn read;
    void    *ctx;
    uint64_t root_off, root_len, leaf_off, leaf_len, data_off;
    uint8_t  internal_comp, tile_comp, tile_type, min_zoom, max_zoom;
    uint8_t *root;              /* inflated */
    uint32_t root_n;
} dlpiece_src_t;

typedef struct {
    uint32_t tiles;             /* addressed */
    uint32_t blobs;             /* stored */
    uint64_t bytes;             /* the file */
} dlpiece_result_t;

/* 0, or -1 with err set. */
int  dlpiece_open(dlpiece_src_t *s, dlpiece_read_fn read, void *ctx, char *err, size_t errn);
void dlpiece_close(dlpiece_src_t *s);

/* Zoom-8 tile (x8, y8)'s tiles at each of zooms[0..nz) into out, from the
 * file's start. 0, or -1 with err set ("cancelled" when progress said
 * stop). Zooms the source lacks are simply empty. */
int dlpiece_cut(dlpiece_src_t *s, uint32_t x8, uint32_t y8, const uint8_t *zooms, int nz,
                FILE *out, dlpiece_progress_fn progress, void *pctx, dlpiece_result_t *res,
                char *err, size_t errn);

/* "Around here", as the CardputerZero's: the 2 x 2 block of zoom-8 tiles
 * whose middle is nearest (lat, lon), so the place is never at an edge
 * or corner of what is fetched. */
void dlpiece_around(double lat, double lon, uint32_t xs[4], uint32_t ys[4]);

/* The piece's path under a maps folder (mapgrid.h):
 * "8/<x>/8-<x>-<y>_12-14_<date>.pmtiles"; and its folder, "8/<x>". */
void dlpiece_name(char *out, size_t n, uint32_t x8, uint32_t y8, uint32_t date);
void dlpiece_folder(char *out, size_t n, uint32_t x8);

/* The PMTiles Hilbert tile id. */
uint64_t dlpiece_zxy_to_id(int z, uint32_t x, uint32_t y);

#ifdef __cplusplus
}
#endif
