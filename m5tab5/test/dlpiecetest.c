/*
 * dlpiecetest.c -- main/dlpiece.c (u-errant-0019): a piece cut from
 * mkdlsrc.py's archive -- leaves, gzip directories, a repeated tile and
 * runs of it -- opened by mapcore's own reader, every tile of the piece
 * there with its bytes and none of its neighbours'; the fixture's z14
 * tiles cut the same way; the ids, "around here" and the names.
 *
 *     dlpiecetest SOURCE X8 Y8
 *
 * SPDX-License-Identifier: MIT
 */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dlpiece.h"
#include "maptile.h"
#include "pmtiles.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int file_read(void *ctx, uint64_t off, uint32_t len, uint8_t *dst)
{
    FILE *f = ctx;
    if (fseeko(f, (off_t)off, SEEK_SET) != 0) return -1;
    return fread(dst, 1, len, f) == len ? 0 : -1;
}
static void *big(size_t n) { return malloc(n); }
static const maptile_alloc_t MEM = { big, NULL, free };

/* mkdlsrc.py's tile_bytes() */
static size_t tile_bytes(int z, uint32_t x, uint32_t y, char *out)
{
    if ((x + y) % 7 == 0 || (z == 14 && x % 64 < 3)) {
        out[0] = 0;
        for (int i = 0; i < 40; i++) strcat(out, "SEA");
        return 120;
    }
    char one[48];
    snprintf(one, sizeof one, "%d/%u/%u ", z, (unsigned)x, (unsigned)y);
    out[0] = 0;
    const int k = 1 + (int)((x * 31 + y) % 9);
    for (int i = 0; i < k; i++) strcat(out, one);
    return strlen(out);
}

static int reads;
static int counting_read(void *ctx, uint64_t off, uint32_t len, uint8_t *dst)
{
    reads++;
    return file_read(ctx, off, len, dst);
}

static bool stop_at_half(void *ctx, uint64_t done, uint64_t total)
{
    (void)ctx;
    return done * 2 <= total;
}

int main(int argc, char **argv)
{
    if (argc < 4) { printf("usage: dlpiecetest SOURCE X8 Y8\n"); return 1; }
    const uint32_t X8 = (uint32_t)atoi(argv[2]), Y8 = (uint32_t)atoi(argv[3]);

    printf("ids: go-pmtiles' numbering, a zoom-8 tile's descendants one run\n");
    CHECK(dlpiece_zxy_to_id(0, 0, 0) == 0, "0/0/0");
    CHECK(dlpiece_zxy_to_id(1, 0, 0) == 1 && dlpiece_zxy_to_id(1, 1, 0) == 4, "z1");
    CHECK(dlpiece_zxy_to_id(14, 4823, 6160) == pmt_zxy_to_tileid(14, 4823, 6160), "as mapcore's");
    {
        uint64_t lo = UINT64_MAX, hi = 0;
        for (uint32_t y = 0; y < 64; y++)
            for (uint32_t x = 0; x < 64; x++) {
                const uint64_t id = dlpiece_zxy_to_id(14, (X8 << 6) + x, (Y8 << 6) + y);
                if (id < lo) lo = id;
                if (id > hi) hi = id;
            }
        CHECK(hi - lo + 1 == 4096, "z14 under one z8 tile spans %llu ids", (unsigned long long)(hi - lo + 1));
    }

    printf("a piece from an archive with leaves, runs and repeats\n");
    FILE *f = fopen(argv[1], "rb");
    CHECK(f != NULL, "source");
    if (!f) return 1;
    dlpiece_src_t s;
    char err[96] = "";
    CHECK(dlpiece_open(&s, counting_read, f, err, sizeof err) == 0, "open: %s", err);
    const uint8_t zooms[2] = { 12, 14 };
    FILE *o = tmpfile();
    dlpiece_result_t res;
    reads = 0;
    CHECK(dlpiece_cut(&s, X8, Y8, zooms, 2, o, NULL, NULL, &res, err, sizeof err) == 0, "cut: %s", err);
    CHECK(res.tiles == 256 + 4096, "%u tiles", (unsigned)res.tiles);
    CHECK(res.blobs < res.tiles, "repeats kept once: %u blobs", (unsigned)res.blobs);
    printf("  %u tiles, %u stored, %llu bytes, %d reads\n", (unsigned)res.tiles, (unsigned)res.blobs,
           (unsigned long long)res.bytes, reads);
    CHECK(reads < 200, "%d reads: long ones, not one a tile", reads);
    fflush(o);
    fseeko(o, 0, SEEK_END);
    CHECK((uint64_t)ftello(o) == res.bytes, "the file is the size said");

    maparchive_t a;
    CHECK(maparchive_open(&a, file_read, o, &MEM) == PMT_OK, "mapcore opens it");
    CHECK(a.pmt.hdr.min_zoom == 12 && a.pmt.hdr.max_zoom == 14, "zooms %u-%u", a.pmt.hdr.min_zoom,
          a.pmt.hdr.max_zoom);
    CHECK(a.pmt.hdr.internal_compression == PMT_COMPRESS_NONE && a.pmt.hdr.tile_compression == 2,
          "compressions");
    static uint8_t buf[4096];
    static char want[4096];
    int bad = 0, missing = 0, extra = 0;
    for (int z = 12; z <= 14; z += 2) {
        const int k = z - 8;
        for (int x = (int)((X8 - 1) << k); x < (int)((X8 + 2) << k); x++)
            for (int y = (int)((Y8 - 1) << k); y < (int)((Y8 + 2) << k); y++) {
                uint32_t len = sizeof buf;
                const pmt_err_t e = pmt_get(&a.pmt, (uint8_t)z, (uint32_t)x, (uint32_t)y, buf, &len);
                const bool inside = (uint32_t)x >> k == X8 && (uint32_t)y >> k == Y8;
                if (!inside) { extra += e == PMT_OK; continue; }
                if (e != PMT_OK) { missing++; continue; }
                const size_t n = tile_bytes(z, (uint32_t)x, (uint32_t)y, want);
                bad += n != len || memcmp(buf, want, n) != 0;
            }
    }
    CHECK(missing == 0, "%d tiles of the piece missing", missing);
    CHECK(bad == 0, "%d tiles with the wrong bytes", bad);
    CHECK(extra == 0, "%d neighbours' tiles in it", extra);
    uint32_t len = sizeof buf;
    CHECK(pmt_get(&a.pmt, 10, X8 << 2, Y8 << 2, buf, &len) != PMT_OK, "no zoom 10");
    maparchive_close(&a);
    fclose(o);

    printf("cancelled halfway: an error, said so\n");
    o = tmpfile();
    CHECK(dlpiece_cut(&s, X8, Y8, zooms, 2, o, stop_at_half, NULL, &res, err, sizeof err) != 0 &&
          strcmp(err, "cancelled") == 0, "cancel: %s", err);
    fclose(o);

    printf("a piece the source has nothing for: empty, but an archive\n");
    o = tmpfile();
    CHECK(dlpiece_cut(&s, X8 + 10, Y8, zooms, 2, o, NULL, NULL, &res, err, sizeof err) == 0 &&
          res.tiles == 0, "empty: %s", err);
    CHECK(maparchive_open(&a, file_read, o, &MEM) == PMT_OK, "mapcore opens the empty one");
    maparchive_close(&a);
    fclose(o);
    dlpiece_close(&s);
    fclose(f);

    printf("the fixture's own z14 tiles, cut by their piece\n");
    f = fopen("fixture.pmtiles", "rb");
    CHECK(f && dlpiece_open(&s, file_read, f, err, sizeof err) == 0, "fixture: %s", err);
    if (f) {
        o = tmpfile();
        CHECK(dlpiece_cut(&s, 4823 >> 6, 6160 >> 6, zooms, 2, o, NULL, NULL, &res, err, sizeof err) == 0,
              "cut: %s", err);
        CHECK(res.tiles == 9, "%u of the fixture's 9", (unsigned)res.tiles);
        maparchive_t fa;
        CHECK(maparchive_open(&a, file_read, o, &MEM) == PMT_OK &&
              maparchive_open(&fa, file_read, f, &MEM) == PMT_OK, "both open");
        static uint8_t b2[1 << 16], b1[1 << 16];
        uint32_t l1 = sizeof b1, l2 = sizeof b2;
        CHECK(pmt_get(&a.pmt, 14, 4823, 6160, b1, &l1) == PMT_OK &&
              pmt_get(&fa.pmt, 14, 4823, 6160, b2, &l2) == PMT_OK && l1 == l2 && !memcmp(b1, b2, l1),
              "14/4823/6160 the same bytes");
        maparchive_close(&a);
        maparchive_close(&fa);
        fclose(o);
        dlpiece_close(&s);
        fclose(f);
    }

    printf("around here, and the names\n");
    uint32_t xs[4], ys[4];
    /* Ann Arbor: zoom-8 x 68.45, y 94.58 -> the nearest corner (68, 95),
     * so the block 67-68 by 94-95 */
    dlpiece_around(42.28, -83.74, xs, ys);
    CHECK(xs[0] == 67 && xs[1] == 68 && ys[0] == 94 && ys[2] == 95, "block %u,%u..%u,%u",
          (unsigned)xs[0], (unsigned)ys[0], (unsigned)xs[3], (unsigned)ys[3]);
    dlpiece_around(10.0, 179.9, xs, ys);
    CHECK(xs[1] == 0 && xs[0] == 255, "across the date line: %u %u", (unsigned)xs[0], (unsigned)xs[1]);
    char name[64];
    dlpiece_name(name, sizeof name, 41, 89, 20261203);
    CHECK(strcmp(name, "8/41/8-41-89_12-14_20261203.pmtiles") == 0, "%s", name);
    dlpiece_folder(name, sizeof name, 41);
    CHECK(strcmp(name, "8/41") == 0, "%s", name);

    printf("\ndlpiecetest: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
