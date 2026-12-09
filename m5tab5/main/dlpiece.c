/*
 * dlpiece.c -- see dlpiece.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "dlpiece.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "inflate.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define HDR_LEN     (127)
#define ROOT_MAX    (16384)
#define LEAF_N      (1024)              /* entries a leaf, when there are leaves */
#define CHUNK       (64u * 1024u)       /* one read of tile data */
#define GAP_MAX     (16u * 1024u)       /* read through a gap this small */
#define INFLATE_MAX (16u * 1024u * 1024u)

#define C_NONE      (1)
#define C_GZIP      (2)

static void say(char *err, size_t n, const char *s)
{
    if (err && n) snprintf(err, n, "%s", s);
}

/* ---- numbers ---------------------------------------------------------- */

static uint64_t le64(const uint8_t *p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

static void put64(uint8_t *p, uint64_t v)
{
    for (int i = 0; i < 8; i++) { p[i] = (uint8_t)v; v >>= 8; }
}

static void put32(uint8_t *p, int32_t v)
{
    uint32_t u = (uint32_t)v;
    for (int i = 0; i < 4; i++) { p[i] = (uint8_t)u; u >>= 8; }
}

/* go-pmtiles' ZxyToID: the ids of all lower zooms, then the Hilbert
 * index at z. */
uint64_t dlpiece_zxy_to_id(int z, uint32_t x, uint32_t y)
{
    uint64_t acc = 0;
    for (int t = 0; t < z; t++) acc += (uint64_t)1 << (2 * t);
    const uint64_t n = (uint64_t)1 << z;
    uint64_t d = 0, tx = x, ty = y;
    for (uint64_t s = n / 2; s > 0; s /= 2) {
        const uint64_t rx = (tx & s) > 0, ry = (ty & s) > 0;
        d += s * s * ((3 * rx) ^ ry);
        if (ry == 0) {
            if (rx == 1) { tx = s - 1 - tx; ty = s - 1 - ty; }
            const uint64_t t = tx; tx = ty; ty = t;
        }
    }
    return acc + d;
}

/* ---- directories ------------------------------------------------------ */

typedef struct {
    uint64_t id, off;
    uint32_t len, run;
} ent_t;

typedef struct {
    ent_t   *e;
    uint32_t n, cap;
} ents_t;

static bool ents_push(ents_t *v, ent_t e)
{
    if (v->n == v->cap) {
        const uint32_t cap = v->cap ? v->cap * 2 : 1024;
        ent_t *p = realloc(v->e, (size_t)cap * sizeof(*p));
        if (!p) return false;
        v->e = p;
        v->cap = cap;
    }
    v->e[v->n++] = e;
    return true;
}

static bool varint(const uint8_t **p, const uint8_t *end, uint64_t *out)
{
    uint64_t v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (*p >= end) return false;
        const uint8_t b = *(*p)++;
        v |= (uint64_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) { *out = v; return true; }
    }
    return false;
}

/* A directory's entries, PMTiles v3: n; the id deltas; the runs; the
 * lengths; the offsets (0: just after the last, else off + 1). */
static bool parse_dir(const uint8_t *b, uint32_t len, ents_t *out)
{
    const uint8_t *p = b, *end = b + len;
    uint64_t n;
    if (!varint(&p, end, &n) || n > len) return false;
    out->n = 0;
    if (n > out->cap) {
        ent_t *e = realloc(out->e, (size_t)n * sizeof(*e));
        if (!e) return false;
        out->e = e;
        out->cap = (uint32_t)n;
    }
    uint64_t id = 0, v;
    for (uint64_t i = 0; i < n; i++) {
        if (!varint(&p, end, &v)) return false;
        id += v;
        out->e[i].id = id;
    }
    for (uint64_t i = 0; i < n; i++) {
        if (!varint(&p, end, &v) || v > UINT32_MAX) return false;
        out->e[i].run = (uint32_t)v;
    }
    for (uint64_t i = 0; i < n; i++) {
        if (!varint(&p, end, &v) || v > UINT32_MAX) return false;
        out->e[i].len = (uint32_t)v;
    }
    for (uint64_t i = 0; i < n; i++) {
        if (!varint(&p, end, &v)) return false;
        if (v == 0 && i > 0) out->e[i].off = out->e[i - 1].off + out->e[i - 1].len;
        else if (v == 0) return false;
        else out->e[i].off = v - 1;
    }
    out->n = (uint32_t)n;
    return true;
}

/* Read and inflate a directory at off. A new buffer, or NULL. */
static uint8_t *load_dir(dlpiece_src_t *s, uint64_t off, uint32_t len, uint32_t *out_n,
                         char *err, size_t errn)
{
    uint8_t *raw = malloc(len ? len : 1);
    if (!raw) { say(err, errn, "out of memory"); return NULL; }
    if (s->read(s->ctx, off, len, raw) != 0) {
        free(raw);
        say(err, errn, "could not read a directory");
        return NULL;
    }
    if (s->internal_comp == C_NONE) { *out_n = len; return raw; }
    if (s->internal_comp != C_GZIP) {
        free(raw);
        say(err, errn, "directories in a compression this cannot read");
        return NULL;
    }
    for (uint32_t cap = len * 6 + 1024; cap <= INFLATE_MAX; cap *= 2) {
        uint8_t *dst = malloc(cap);
        if (!dst) break;
        uint32_t n = cap;
        const inf_err_t e = inflate_auto(raw, len, dst, &n);
        if (e == INF_OK) { free(raw); *out_n = n; return dst; }
        free(dst);
        if (e != INF_EOUTPUT) break;
    }
    free(raw);
    say(err, errn, "a directory would not inflate");
    return NULL;
}

int dlpiece_open(dlpiece_src_t *s, dlpiece_read_fn read, void *ctx, char *err, size_t errn)
{
    memset(s, 0, sizeof(*s));
    s->read = read;
    s->ctx = ctx;
    uint8_t h[HDR_LEN];
    if (read(ctx, 0, HDR_LEN, h) != 0) { say(err, errn, "could not read the header"); return -1; }
    if (memcmp(h, "PMTiles", 7) != 0 || h[7] != 3) { say(err, errn, "not PMTiles v3"); return -1; }
    s->root_off = le64(h + 8);
    s->root_len = le64(h + 16);
    s->leaf_off = le64(h + 40);
    s->leaf_len = le64(h + 48);
    s->data_off = le64(h + 56);
    s->internal_comp = h[97];
    s->tile_comp = h[98];
    s->tile_type = h[99];
    s->min_zoom = h[100];
    s->max_zoom = h[101];
    if (s->root_len == 0 || s->root_len > ROOT_MAX) { say(err, errn, "a root directory out of bounds"); return -1; }
    s->root = load_dir(s, s->root_off, (uint32_t)s->root_len, &s->root_n, err, errn);
    return s->root ? 0 : -1;
}

void dlpiece_close(dlpiece_src_t *s)
{
    free(s->root);
    s->root = NULL;
}

/* Every tile entry in [lo, hi] under a directory, clipped, in id order;
 * leaves followed where they cover any of it. */
static int collect(dlpiece_src_t *s, const uint8_t *dir, uint32_t dir_n, uint64_t lo, uint64_t hi,
                   ents_t *out, int depth, char *err, size_t errn)
{
    if (depth > 4) { say(err, errn, "directories nested too deep"); return -1; }
    ents_t d = { 0 };
    if (!parse_dir(dir, dir_n, &d)) { free(d.e); say(err, errn, "a directory would not parse"); return -1; }
    int rc = 0;
    for (uint32_t i = 0; i < d.n && rc == 0; i++) {
        const ent_t e = d.e[i];
        if (e.run == 0) {
            /* a leaf: ids from its first to the next entry's */
            const uint64_t last = i + 1 < d.n ? d.e[i + 1].id - 1 : UINT64_MAX;
            if (e.id > hi || last < lo) continue;
            uint32_t n;
            uint8_t *leaf = load_dir(s, s->leaf_off + e.off, e.len, &n, err, errn);
            if (!leaf) { rc = -1; break; }
            rc = collect(s, leaf, n, lo, hi, out, depth + 1, err, errn);
            free(leaf);
            continue;
        }
        const uint64_t last = e.id + e.run - 1;
        if (e.id > hi || last < lo) continue;
        ent_t c = e;
        if (c.id < lo) { c.run -= (uint32_t)(lo - c.id); c.id = lo; }
        if (c.id + c.run - 1 > hi) c.run = (uint32_t)(hi - c.id + 1);
        if (!ents_push(out, c)) { say(err, errn, "out of memory"); rc = -1; }
    }
    free(d.e);
    return rc;
}

/* ---- writing ---------------------------------------------------------- */

static uint8_t *put_varint(uint8_t *p, uint64_t v)
{
    while (v >= 0x80) { *p++ = (uint8_t)(v | 0x80); v >>= 7; }
    *p++ = (uint8_t)v;
    return p;
}

/* entries [a, b) into buf (room for 40 bytes an entry); its length */
static uint32_t serialize(const ent_t *e, uint32_t a, uint32_t b, uint8_t *buf)
{
    uint8_t *p = put_varint(buf, b - a);
    uint64_t last = 0;
    for (uint32_t i = a; i < b; i++) { p = put_varint(p, e[i].id - last); last = e[i].id; }
    for (uint32_t i = a; i < b; i++) p = put_varint(p, e[i].run);
    for (uint32_t i = a; i < b; i++) p = put_varint(p, e[i].len);
    for (uint32_t i = a; i < b; i++) {
        const bool next = i > a && e[i].off == e[i - 1].off + e[i - 1].len;
        p = put_varint(p, next ? 0 : e[i].off + 1);
    }
    return (uint32_t)(p - buf);
}

/* src_off -> dst_off, for repeats: open addressing, a power of two. */
typedef struct {
    uint64_t *key, *val;
    uint32_t  mask;
} omap_t;

static bool omap_init(omap_t *m, uint32_t n)
{
    uint32_t cap = 1024;
    while (cap < n * 2) cap *= 2;
    m->key = malloc((size_t)cap * sizeof(uint64_t));
    m->val = malloc((size_t)cap * sizeof(uint64_t));
    m->mask = cap - 1;
    if (!m->key || !m->val) return false;
    memset(m->key, 0xff, (size_t)cap * sizeof(uint64_t));
    return true;
}

static void omap_free(omap_t *m) { free(m->key); free(m->val); }

static uint64_t *omap_slot(omap_t *m, uint64_t k, bool *found)
{
    uint32_t i = (uint32_t)((k * 0x9E3779B97F4A7C15ull) >> 32) & m->mask;
    while (m->key[i] != UINT64_MAX && m->key[i] != k) i = (i + 1) & m->mask;
    *found = m->key[i] == k;
    m->key[i] = k;
    return &m->val[i];
}

static double tile_lon(double x, double n) { return x / n * 360.0 - 180.0; }
static double tile_lat(double y, double n)
{
    return atan(sinh(M_PI * (1.0 - 2.0 * y / n))) * 180.0 / M_PI;
}

int dlpiece_cut(dlpiece_src_t *s, uint32_t x8, uint32_t y8, const uint8_t *zooms, int nz,
                FILE *out, dlpiece_progress_fn progress, void *pctx, dlpiece_result_t *res,
                char *err, size_t errn)
{
    memset(res, 0, sizeof(*res));
    ents_t src = { 0 };
    int rc = -1;
    uint8_t minz = 255, maxz = 0;
    for (int k = 0; k < nz; k++) {
        const int z = zooms[k];
        if (z < DLPIECE_Z || z > 24) { say(err, errn, "a zoom out of range"); goto out; }
        if (z < minz) minz = (uint8_t)z;
        if (z > maxz) maxz = (uint8_t)z;
        if (z < s->min_zoom || z > s->max_zoom) continue;
        /* the descendants: one run of 4^(z-8) ids from the least corner's */
        const int k8 = z - DLPIECE_Z;
        const uint32_t side = 1u << k8;
        uint64_t lo = UINT64_MAX;
        for (uint32_t dy = 0; dy < side; dy++)
            for (uint32_t dx = 0; dx < side; dx++) {
                const uint64_t id = dlpiece_zxy_to_id(z, (x8 << k8) + dx, (y8 << k8) + dy);
                if (id < lo) lo = id;
            }
        const uint64_t hi = lo + ((uint64_t)side * side) - 1;
        if (collect(s, s->root, s->root_n, lo, hi, &src, 0, err, errn) != 0) goto out;
    }
    if (minz == 255) { say(err, errn, "no zooms"); goto out; }

    /* where each tile goes: the first of each blob takes the next bytes */
    ents_t dst = { 0 };
    omap_t seen;
    if (!omap_init(&seen, src.n + 1)) { omap_free(&seen); say(err, errn, "out of memory"); goto out; }
    ents_t blobs = { 0 };                      /* id unused; off: src, run: unused, len */
    uint64_t data_len = 0;
    for (uint32_t i = 0; i < src.n && rc == -1; i++) {
        bool found;
        uint64_t *slot = omap_slot(&seen, src.e[i].off, &found);
        if (!found) {
            *slot = data_len;
            const ent_t b = { data_len, src.e[i].off, src.e[i].len, 0 };
            if (!ents_push(&blobs, b)) { say(err, errn, "out of memory"); break; }
            data_len += src.e[i].len;
        }
        const ent_t d = { src.e[i].id, *slot, src.e[i].len, src.e[i].run };
        /* a run that carries on: the same tile for the next ids */
        if (dst.n && dst.e[dst.n - 1].off == d.off && dst.e[dst.n - 1].len == d.len &&
            dst.e[dst.n - 1].id + dst.e[dst.n - 1].run == d.id)
            dst.e[dst.n - 1].run += d.run;
        else if (!ents_push(&dst, d)) { say(err, errn, "out of memory"); break; }
        res->tiles += src.e[i].run;
    }
    omap_free(&seen);
    if (blobs.n == 0 && src.n) goto done;      /* out of memory above */
    res->blobs = blobs.n;

    /* the directories: the root alone if it fits, else leaves of LEAF_N */
    {
        uint8_t *root = NULL, *leaves = NULL;
        uint32_t root_len = 0, leaves_len = 0;
        const size_t room = (size_t)(dst.n + 1) * 40 + 16;
        root = malloc(room);
        if (!root) { say(err, errn, "out of memory"); goto done; }
        root_len = dst.n ? serialize(dst.e, 0, dst.n, root) : serialize(dst.e, 0, 0, root);
        if (root_len > ROOT_MAX - HDR_LEN) {
            leaves = malloc(room);
            const uint32_t nleaf = (dst.n + LEAF_N - 1) / LEAF_N;
            ent_t *le = malloc((size_t)nleaf * sizeof(*le));
            if (!leaves || !le) { free(le); free(leaves); free(root); say(err, errn, "out of memory"); goto done; }
            for (uint32_t L = 0; L < nleaf; L++) {
                const uint32_t a = L * LEAF_N, b = a + LEAF_N < dst.n ? a + LEAF_N : dst.n;
                const uint32_t n = serialize(dst.e, a, b, leaves + leaves_len);
                le[L] = (ent_t){ dst.e[a].id, leaves_len, n, 0 };
                leaves_len += n;
            }
            root_len = serialize(le, 0, nleaf, root);
            free(le);
            if (root_len > ROOT_MAX - HDR_LEN) {
                free(leaves); free(root);
                say(err, errn, "too many tiles for one piece");
                goto done;
            }
        }

        static const char META[] = "{}";
        const uint64_t root_off = HDR_LEN, meta_off = root_off + root_len;
        const uint64_t leaf_off = meta_off + 2, data_off = leaf_off + leaves_len;
        uint8_t h[HDR_LEN] = { 0 };
        memcpy(h, "PMTiles", 7);
        h[7] = 3;
        put64(h + 8, root_off);  put64(h + 16, root_len);
        put64(h + 24, meta_off); put64(h + 32, 2);
        put64(h + 40, leaf_off); put64(h + 48, leaves_len);
        put64(h + 56, data_off); put64(h + 64, data_len);
        put64(h + 72, res->tiles); put64(h + 80, dst.n); put64(h + 88, blobs.n);
        h[96] = 1;                             /* clustered: data in id order */
        h[97] = C_NONE;
        h[98] = s->tile_comp;
        h[99] = s->tile_type;
        h[100] = minz;
        h[101] = maxz;
        const double n8 = 256.0;
        const double w = tile_lon(x8, n8), e = tile_lon(x8 + 1, n8);
        const double nn = tile_lat(y8, n8), ss = tile_lat(y8 + 1, n8);
        put32(h + 102, (int32_t)lround(w * 1e7));
        put32(h + 106, (int32_t)lround(ss * 1e7));
        put32(h + 110, (int32_t)lround(e * 1e7));
        put32(h + 114, (int32_t)lround(nn * 1e7));
        h[118] = maxz;
        put32(h + 119, (int32_t)lround((w + e) / 2 * 1e7));
        put32(h + 123, (int32_t)lround((nn + ss) / 2 * 1e7));

        const bool ok = fwrite(h, 1, HDR_LEN, out) == HDR_LEN &&
                        fwrite(root, 1, root_len, out) == root_len &&
                        fwrite(META, 1, 2, out) == 2 &&
                        (!leaves_len || fwrite(leaves, 1, leaves_len, out) == leaves_len);
        free(leaves);
        free(root);
        if (!ok) { say(err, errn, "could not write the card"); goto done; }
        res->bytes = data_off + data_len;
    }

    /* the tile data: blobs in order, a read through runs that touch or
     * nearly touch in the source, CHUNK at a time */
    {
        uint8_t *buf = malloc(CHUNK + GAP_MAX);
        if (!buf) { say(err, errn, "out of memory"); goto done; }
        uint64_t done = 0;
        if (progress && !progress(pctx, 0, data_len)) { free(buf); say(err, errn, "cancelled"); goto done; }
        for (uint32_t i = 0; i < blobs.n; ) {
            /* blobs i..j-1, one span of the source no more than CHUNK */
            const uint64_t start = blobs.e[i].off;
            uint64_t end = start + blobs.e[i].len;
            uint32_t j = i + 1;
            while (j < blobs.n && blobs.e[j].off >= end && blobs.e[j].off - end <= GAP_MAX &&
                   blobs.e[j].off + blobs.e[j].len - start <= CHUNK) {
                end = blobs.e[j].off + blobs.e[j].len;
                j++;
            }
            if (blobs.e[i].len > CHUNK) {
                /* one tile larger than a chunk: in pieces */
                for (uint32_t k = 0; k < blobs.e[i].len; ) {
                    const uint32_t m = blobs.e[i].len - k > CHUNK ? CHUNK : blobs.e[i].len - k;
                    if (s->read(s->ctx, s->data_off + start + k, m, buf) != 0 ||
                        fwrite(buf, 1, m, out) != m) {
                        free(buf); say(err, errn, "a read or a write failed"); goto done;
                    }
                    k += m;
                }
                done += blobs.e[i].len;
                j = i + 1;
            } else {
                if (s->read(s->ctx, s->data_off + start, (uint32_t)(end - start), buf) != 0) {
                    free(buf); say(err, errn, "could not read tile data"); goto done;
                }
                for (uint32_t k = i; k < j; k++) {
                    if (fwrite(buf + (blobs.e[k].off - start), 1, blobs.e[k].len, out) != blobs.e[k].len) {
                        free(buf); say(err, errn, "could not write the card"); goto done;
                    }
                    done += blobs.e[k].len;
                }
            }
            i = j;
            if (progress && !progress(pctx, done, data_len)) { free(buf); say(err, errn, "cancelled"); goto done; }
        }
        free(buf);
    }
    rc = 0;
done:
    free(blobs.e);
    free(dst.e);
out:
    free(src.e);
    return rc;
}

/* ---- names and places ------------------------------------------------- */

void dlpiece_around(double lat, double lon, uint32_t xs[4], uint32_t ys[4])
{
    const double n = 256.0;
    if (lat > 85.0511) lat = 85.0511;
    if (lat < -85.0511) lat = -85.0511;
    const double fx = (lon + 180.0) / 360.0 * n;
    const double r = lat * M_PI / 180.0;
    const double fy = (1.0 - log(tan(r) + 1.0 / cos(r)) / M_PI) / 2.0 * n;
    /* the block's middle is a tile corner: the nearest one */
    int x0 = (int)lround(fx) - 1, y0 = (int)lround(fy) - 1;
    if (y0 < 0) y0 = 0;
    if (y0 > 254) y0 = 254;
    for (int i = 0; i < 4; i++) {
        xs[i] = (uint32_t)((x0 + (i & 1) + 256) % 256);
        ys[i] = (uint32_t)(y0 + (i >> 1));
    }
}

void dlpiece_name(char *out, size_t n, uint32_t x8, uint32_t y8, uint32_t date)
{
    snprintf(out, n, "8/%u/8-%u-%u_12-14_%08u.pmtiles", (unsigned)x8, (unsigned)x8, (unsigned)y8,
             (unsigned)date);
}

void dlpiece_folder(char *out, size_t n, uint32_t x8)
{
    snprintf(out, n, "8/%u", (unsigned)x8);
}
