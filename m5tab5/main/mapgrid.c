/*
 * mapgrid.c -- see mapgrid.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "mapgrid.h"

#include <stdio.h>
#include <string.h>

/* Digits at *p into *v; false if none or too many. */
static bool num(const char **p, uint32_t *v, int max_digits)
{
    const char *s = *p;
    uint32_t r = 0;
    int n = 0;
    while (*s >= '0' && *s <= '9') {
        if (++n > max_digits) return false;
        r = r * 10 + (uint32_t)(*s++ - '0');
    }
    if (!n) return false;
    *v = r;
    *p = s;
    return true;
}

bool mapgrid_parse_name(const char *name, uint32_t *x, uint32_t *y,
                        uint32_t *zooms, uint32_t *date)
{
    const char *p = name;
    uint32_t z, xx, yy, d, mask = 0;
    if (!num(&p, &z, 2) || z != MAPGRID_Z || *p++ != '-') return false;
    if (!num(&p, &xx, 3) || *p++ != '-') return false;
    if (!num(&p, &yy, 3) || *p++ != '_') return false;
    if (xx >= (1u << MAPGRID_Z) || yy >= (1u << MAPGRID_Z)) return false;
    for (;;) {
        uint32_t zz;
        if (!num(&p, &zz, 2) || zz < MAPGRID_Z || zz > 31) return false;
        mask |= 1u << zz;
        if (*p == '-') { p++; continue; }
        if (*p++ != '_') return false;
        break;
    }
    const char *ds = p;
    if (!num(&p, &d, 8) || p - ds != 8) return false;
    const uint32_t mo = d / 100 % 100, dd = d % 100;
    if (mo < 1 || mo > 12 || dd < 1 || dd > 31) return false;
    if (strcmp(p, ".pmtiles") != 0) return false;
    *x = xx;
    *y = yy;
    *zooms = mask;
    *date = d;
    return true;
}

void mapgrid_format_name(char *buf, int cap, uint32_t x, uint32_t y,
                         uint32_t zooms, uint32_t date)
{
    int n = snprintf(buf, (size_t)cap, "%d-%u-%u", MAPGRID_Z, (unsigned)x, (unsigned)y);
    char sep = '_';
    for (int z = MAPGRID_Z; z < 32 && n < cap; z++) {
        if (!(zooms & (1u << z))) continue;
        n += snprintf(buf + n, (size_t)(cap - n), "%c%d", sep, z);
        sep = '-';
    }
    if (n < cap) snprintf(buf + n, (size_t)(cap - n), "_%08u.pmtiles", (unsigned)date);
}

void mapgrid_format_path(char *buf, int cap, uint32_t x, uint32_t y,
                         uint32_t zooms, uint32_t date)
{
    const int n = snprintf(buf, (size_t)cap, "%d/%u/", MAPGRID_Z, (unsigned)x);
    if (n < cap) mapgrid_format_name(buf + n, cap - n, x, y, zooms, date);
}

void mapgrid_init(mapgrid_t *g, const mapgrid_io_t *io)
{
    memset(g, 0, sizeof(*g));
    g->io = *io;
    for (int i = 0; i < MAPGRID_OPEN; i++) g->open[i].cell = -1;
}

static void close_slot(mapgrid_t *g, int i)
{
    if (g->open[i].cell < 0) return;
    maparchive_close(&g->open[i].arc);
    if (g->open[i].file) g->io.close(g->io.ctx, g->open[i].file);
    g->open[i].file = NULL;
    g->open[i].cell = -1;
}

void mapgrid_reset(mapgrid_t *g)
{
    for (int i = 0; i < MAPGRID_OPEN; i++) close_slot(g, i);
    g->n = 0;
}

/* Where key is, or where it would go: the first index with a key >= it. */
static int find(const mapgrid_t *g, uint16_t key)
{
    int lo = 0, hi = g->n;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (g->cell[mid].key < key) lo = mid + 1; else hi = mid;
    }
    return lo;
}

bool mapgrid_add_name(mapgrid_t *g, uint8_t vol, const char *name, bool flat)
{
    uint32_t x, y, zooms, date;
    if (!mapgrid_parse_name(name, &x, &y, &zooms, &date)) return false;
    const uint16_t key = (uint16_t)(x << 8 | y);
    const int at = find(g, key);
    if (at < g->n && g->cell[at].key == key) {
        if (g->cell[at].date >= date) return true;      /* an older one */
        for (int i = 0; i < MAPGRID_OPEN; i++)
            if (g->open[i].cell == at) close_slot(g, i);
        g->cell[at] = (mapgrid_cell_t){ key, vol, flat ? 1 : 0, zooms, date };
        return true;
    }
    if (g->n >= MAPGRID_CELLS) return true;
    memmove(&g->cell[at + 1], &g->cell[at], (size_t)(g->n - at) * sizeof(g->cell[0]));
    for (int i = 0; i < MAPGRID_OPEN; i++)
        if (g->open[i].cell >= at) g->open[i].cell++;
    g->cell[at] = (mapgrid_cell_t){ key, vol, flat ? 1 : 0, zooms, date };
    g->n++;
    return true;
}

/* The cell holding z/x/y, or -1. */
static int cell_of(const mapgrid_t *g, uint8_t z, uint32_t x, uint32_t y)
{
    if (z < MAPGRID_Z || z > 31 || !g->n) return -1;
    const uint16_t key = (uint16_t)((x >> (z - MAPGRID_Z)) << 8 | (y >> (z - MAPGRID_Z)));
    const int at = find(g, key);
    if (at >= g->n || g->cell[at].key != key) return -1;
    return (g->cell[at].zooms & (1u << z)) ? at : -1;
}

bool mapgrid_covers(const mapgrid_t *g, uint8_t z, uint32_t x, uint32_t y)
{
    return cell_of(g, z, x, y) >= 0;
}

maparchive_t *mapgrid_archive(mapgrid_t *g, uint8_t z, uint32_t x, uint32_t y)
{
    const int c = cell_of(g, z, x, y);
    if (c < 0) return NULL;
    g->tick++;
    int lru = -1;
    for (int i = 0; i < MAPGRID_OPEN; i++) {
        if (g->open[i].cell == c) {
            g->open[i].used = g->tick;
            return &g->open[i].arc;
        }
    }
    for (int i = 0; i < MAPGRID_OPEN && lru < 0; i++)     /* a free one */
        if (g->open[i].cell < 0) lru = i;
    if (lru < 0) {                                          /* else the oldest */
        lru = 0;
        for (int i = 1; i < MAPGRID_OPEN; i++)
            if (g->open[i].used < g->open[lru].used) lru = i;
    }
    close_slot(g, lru);

    const mapgrid_cell_t *cell = &g->cell[c];
    char name[64];
    if (cell->flat)
        mapgrid_format_name(name, sizeof(name), cell->key >> 8, cell->key & 0xff, cell->zooms, cell->date);
    else
        mapgrid_format_path(name, sizeof(name), cell->key >> 8, cell->key & 0xff, cell->zooms, cell->date);
    void *f = g->io.open(g->io.ctx, cell->vol, name);
    if (!f) return NULL;
    if (maparchive_open_cap(&g->open[lru].arc, g->io.read, f, &g->io.mem, MAPGRID_DIR_CAP) != PMT_OK) {
        maparchive_close(&g->open[lru].arc);
        g->io.close(g->io.ctx, f);
        return NULL;
    }
    g->open[lru].file = f;
    g->open[lru].cell = c;
    g->open[lru].used = g->tick;
    return &g->open[lru].arc;
}
