/*
 * errant.c -- the map from the card and the network, with the
 * receiver's position on it. Milestones 1 and 2.
 *
 * What runs:
 *
 *   tab5io        the I2C bus and expanders (LCD_RST, CHG_EN)
 *   lcd, gfx      the panel, turned to landscape (GFX_ROT_270, the way
 *                 up lothesome-audio-analyzer found for the original's
 *                 setRotation(3))
 *   storage       the card and a USB drive, through feckless-storage;
 *                 every .pmtiles in either root is opened (mapset.h)
 *   gnss          the M135 on GPIO6/7, its own task
 *   network       Wi-Fi through the C6 and USB Ethernet, through
 *                 feckless-network; saved networks are defeatist's
 *   render task   core 1: one tile at a time, from the cache, the card
 *                 or the network (tilesrc.h, netremote.h)
 *   touch         the panel's controller, turned with the picture
 *   setup         M5Launcher's saved networks imported (launcher_import.h),
 *                 or the setup portal (portal.h): with nothing saved, or
 *                 with a touch in the first two seconds, as the original
 *   this loop     follow the fix (or a pan), draw, the button row, the
 *                 settings and saved points panels, the setup box over
 *                 the map, saved points and the guide to one, touch
 *
 * What the original did that this does not yet: zoom levels other than z14, the compass, waypoints, Wi-Fi location,
 * the world map floor, the night palette's automatic switch.
 * ARCHITECTURE.md has the milestones.
 *
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/stat.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"         /* 0048: esp_restart, the box's end */
#include "esp_timer.h"
#include "ff.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "gfx.h"
#include "lcd.h"
#include "storage.h"
#include "rtc8130.h"
#include "battery.h"         /* 0048 */
#include "batttext.h"        /* 0060 */
#include "tab5io.h"
#include "touch.h"
#include "usbhost.h"

#include "ethernet.h"
#include "feckless_abi.h"            /* 0043 */
#include "feckless_abi_network.h"
#include "feckless_abi_nvs.h"           /* 0061: the language, kept */
#include "feckless_abi_storage.h"
#include "feckless_box.h"          /* u-errant-0002 */
#include "feckless_launcher.h"     /* 0047: the settings' way back */
#include "feckless_net.h"
#include "wifi.h"
#include "wifistore.h"

#include "ffread.h"
#include "builddate.h"
#include "gnss.h"
#include "launcher_import.h"
#include "mapconfig.h"
#include "mapset.h"
#include "maptile.h"
#include "handling.h"
#include "imu.h"
#include "mapview.h"
#include "motion.h"
#include "places.h"
#include "trust.h"
#include "wifiloc.h"
#include "style.h"
#include "sun.h"
#include "netremote.h"
#include "portal.h"
#include "dlrun.h"      /* u-errant-0019: maps downloaded on the device */
#include "dlpiece.h"
#include "feckless_keyboard.h"   /* u-errant-0015: the form on the glass */
#include "tilesrc.h"
#include "uirow.h"
#include "waypoints.h"
#include "worldtile.h"
#include "libversions.h"     /* generated: cmake/libversions.cmake (0037) */
#include "lastfix.h"
#include "area.h"
#include "aop.h"
#include "mercator.h"
#include "i18n.h"            /* 0061 */
#include "fonts.h"           /* 0063 */

static const char *TAG = "errant";

/* The way up for the original's setRotation(3); see the top of this file. */
#define VIEW_ROTATION   (GFX_ROT_270)
#define BACKLIGHT_PCT   (80)

/* The status strip along the top. */
#define STATUS_H        (36)
#define TEXT_SCALE      (2)

/* The zoom everything is drawn at this milestone.
 * src: original/mapconfig.h Z_FLOOR. */
#define VIEW_ZOOM       (Z_FLOOR)

/* src: original/mapengine.cpp draw_marker(): blue with a good 3D fix,
 * grey with a coarse one. */
#define MARKER_R        (12)
/* u-errant-0017: the world backdrop's magnification standing in for a
 * missing map: z0 drawn four times over is about z2, a continent across
 * the screen. */
#define WORLD_MAG       (4)
#define COL_FINE        RGB(30, 120, 230)
#define COL_COARSE      RGB(130, 130, 130)
#define COL_RING        RGB(255, 255, 255)
#define COL_STATUS_BG   RGB(0, 0, 0)
#define COL_STATUS_FG   RGB(255, 255, 255)
#define COL_WAIT        RGB(240, 180, 60)
/* The status bar's ground when the checks hold one flag, and several
 * (0033). src: chosen, dark enough that the white line reads on them. */
#define COL_TRUST_ODD   RGB(140, 95, 10)
#define COL_TRUST_BAD   RGB(150, 25, 25)

/* 0061: the language, a byte in NVS, as Defeatist keeps its own: the one
 * setting kept across a restart -- a map that comes up in a language the
 * reader cannot read has to be found back to every time otherwise. The
 * namespace is the one standalone.c gives the box. */
#define ERRANT_NVS_NS   "errant"        /* NVS allows 15 characters */
#define LANG_NVS_KEY    "lang"

/* The saved networks are defeatist's list, so a network joined there is
 * joined here (0007 shares the partition); since 0046 the launcher opens
 * it, standalone.c when this is the .bin. */

/* Where the network's tile cache lives. The original's was /t
 * (original/tilecache.cpp CACHE_DIR); dotted and hidden since 0023, as
 * the other files this writes, and an existing /t is renamed to it so
 * its tiles are kept. */
/* 0042: the files this keeps on the card keep the old name, .aimless.*,
 * so a card written before the rename is read as it was. */
#define CACHE_SUBDIR    "/.aimless.tiles"
#define CACHE_OLD       "/t"

/* The render task. src: original/mapengine.cpp's worker, pinned to
 * core 1 so a slow network fetch never holds up the screen or GNSS on
 * core 0. Its stack has the TLS handshake on it: mbedTLS's is several KB.
 * src: chosen, with headroom; the high-water mark is logged. */
#define RENDER_CORE     (1)
#define RENDER_PRIO     (4)
#define RENDER_STACK    (16384)

/* src: chosen. How often tiles that failed are tried again. */
#define REDO_ERRORS_US  (30 * 1000000LL)
/* How long a place block that would not read waits to be tried again.
 * src: original/mapengine.cpp ensure_place_blocks(), 20 s. */
#define PLACES_RETRY_US (20 * 1000000LL)

/* The backlight by daylight (0015). Day is what it always was here; the
 * other two are the original's levels on its 0-255 scale as percent.
 * src: original/tab5_map.cpp BRIGHT_NIGHT 60 and BRIGHT_DUSK 140, both
 * judgements there (original/PROVENANCE.md): 60/255 and 140/255. */
#define BRIGHT_NIGHT_PCT (24)
#define BRIGHT_DUSK_PCT  (55)
/* Either side of sunrise and sunset, the dusk step.
 * src: original/tab5_map.cpp DUSK_HALFWIDTH_MIN, civil twilight's rough
 * length at mid latitudes. */
#define DUSK_HALF_MIN    (30.0)

/* A touch this long after the screen comes up asks for Wi-Fi setup.
 * src: original/tab5_map.cpp wantsSetup(), two seconds. */
#define SETUP_WINDOW_US (2 * 1000000LL)
/* src: original/tab5_map.cpp wantsSetup(): it polled every 20 ms. */
#define SETUP_POLL_MS   (20)
/* How long the radio may take to come up for the portal before setup
 * gives up. src: chosen; wifi_start() is about two seconds (wifi.h). */
#define SETUP_RADIO_US  (30 * 1000000LL)
/* How long the result stays in the box after setup ends. src: chosen. */
#define SETUP_NOTE_US   (8 * 1000000LL)
/* The setup box, along the bottom of the map. src: chosen, three lines
 * of TEXT_SCALE text with room between. */
#define SETUP_MARGIN    (40)
#define SETUP_PAD       (14)
#define SETUP_LINE      (GFX_GLYPH_H(TEXT_SCALE) + 10)
#define SETUP_H         (SETUP_PAD * 2 + SETUP_LINE * 3)
/* 0062: the box's lines, sized for a translation: CJK is three bytes a
 * character, and a Romance sentence a third longer than the English. */
#define SETUP_A_N       (192)
#define SETUP_B_N       (320)
#define COL_SETUP_BG    RGB(20, 20, 20)
#define COL_SETUP_EDGE  RGB(240, 180, 60)

static maparchive_t s_arc[MAPSET_MAX];
static ffread_t    *s_file[MAPSET_MAX];
static mapset_t     s_set;
static maprender_t  s_render;

/* u-errant-0012: maptile.c's pause in a long draw. In a box vTaskDelay is
 * a host call, so the window ends and the core's tick (and the interrupt
 * watchdog's check of it) gets in; a delay of 0 only yields. */
void maprender_breathe(void)
{
    vTaskDelay(0);
}
static mapview_t    s_view;
static tilesrc_t    s_src = { .local = &s_set };
/* Everything in s_view, between the render task and this loop. The
 * draw itself runs outside it (mapview_take()). */
static SemaphoreHandle_t s_lock;
static volatile bool s_dirty;
static volatile bool s_online;
/* The palette this loop wants, and the one the render task has drawn
 * with. The style is global and the render task is what uses it, so the
 * render task changes it, between tiles (0015). */
static volatile bool s_want_dark;
static bool s_dark;

/* The controls (0016). This loop's own; nothing else reads them. */
static ui_theme_t  s_theme;         /* the palette override */
static ui_bright_t s_bright;        /* the backlight override */
static bool        s_sun_dark;      /* what the sun alone says, for the panel */
static int         s_backlight = -1;    /* percent in force; -1 to reapply */
static bool        s_panel;         /* the settings panel is open */
static bool        s_screen_off;
/* Names on the map (0029). src: original/mapengine.cpp g_labels_on: on
 * until turned off, and not kept across a restart, as the other rows. */
static bool        s_labels = true;
/* The parked dim (0031): when the screen was last touched, in ms, and
 * whether the backlight is dimmed for it now. */
static uint32_t    s_touch_ms;
static bool        s_idle_dim;
/* The Tab5's accelerometer (0032): whether it came up, and what it says
 * about being handled. Main loop only. */
static bool        s_imu;
static handling_t  s_hand;
/* The consistency checks (0033), and the RTC they hold GNSS time to: its
 * time when last read or written, and the uptime then, so it is carried
 * forward without a read every pass. 0: it cannot vouch for one. */
static trust_t     s_trust;
/*
 * Wi-Fi location (0035). The table is the wifiloc task's alone; the
 * estimate, which the main loop reads, is behind s_wl_lock. Off at boot,
 * as the original's: scanning and recording access points is something
 * to opt into, not a default whenever the board is on.
 */
static wifiloc_db_t      s_wl;
static volatile bool     s_wl_ready;    /* the table exists */
static volatile bool     s_wl_on;
static volatile bool     s_wl_flush;    /* turned off: write it now */
static volatile uint32_t s_wl_count;
static SemaphoreHandle_t s_wl_lock;
static wifiloc_est_t     s_wl_est;
static uint32_t          s_wl_est_ms;
static bool              s_wl_est_ok;
/* What the map is shown when the receiver has nothing (0035). */
static bool              s_estimated;
static float             s_est_acc;
static int               s_est_used;
static int64_t     s_rtc_epoch;
static int64_t     s_rtc_at_us;

/*
 * Place names (0030). Two indexes, the z12 block's localities and
 * neighbourhoods and the z6 block's regions and countries, each with a
 * spare the render task fills and swaps in under s_lock, as the
 * original's g_place_idx and w_place_idx: the status line reads one
 * while the other is built. The position they are for, published by
 * the main loop under s_lock. [0] fine, [1] coarse.
 */
static places_index_t *s_pidx[2], *s_pidx_w[2];
static bool        s_pidx_ok[2];
static tile_id_t   s_pidx_have[2];
static int64_t     s_pidx_retry[2];
static bool        s_place_at;
static double      s_place_wx, s_place_wy;
static places_t    s_places;
/* Pan: the view follows an anchor, which is the marker until a pan moves
 * it (original/mapengine.cpp g_anchor_wx). In tiles at VIEW_ZOOM. */
static bool        s_panning;
static double      s_anchor_x, s_anchor_y;
static bool        s_mark_ok;       /* a measured position, to draw */
static double      s_mark_x, s_mark_y;

/* The area cache (0026): the walk, under s_lock, stepped by the render
 * task between the tiles the screen wants; and the button's confirm. */
static area_t      s_area;
static int64_t     s_area_armed_until;

/* Saved points (0017): the list, the panel and its page. */
static wp_list_t   s_wp;
static bool        s_pins;          /* the panel is open */
static int         s_pins_scroll;

/* The licences page (0037): open, and its first line on screen. */
static bool        s_about;
/* u-errant-0018/0019: the receiver page, and the maps page it leads to. */
static bool        s_rx, s_maps;
static int         s_about_scroll;

/* 0063: the fonts prompt is up (fonts.h). */
static bool        s_fonts_ask;

/*
 * Wi-Fi setup, as this loop moves through it. Read by the network's
 * hooks from its own task, so a single word.
 *
 *   SETUP_NONE     nothing to do, or done
 *   SETUP_IMPORT   reading M5Launcher's networks; the portal waits on it
 *   SETUP_WANT     the radio is wanted for the portal and coming up
 *   SETUP_ACTIVE   the portal is running
 */
typedef enum { SETUP_NONE = 0, SETUP_IMPORT, SETUP_WANT, SETUP_ACTIVE } setup_t;
static volatile setup_t s_setup;
static int64_t s_setup_since;       /* when WANT began, for SETUP_RADIO_US */
/* What happened, shown in the box for SETUP_NOTE_US after setup ends. */
static char    s_setup_note[SETUP_A_N];
static int64_t s_setup_note_until;

/* ---- memory: PSRAM for the big buffers, internal RAM for the hot ones,
 * as original/mapengine.cpp alloc_all() ---- */
static void *mem_big(size_t n)  { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void *mem_fast(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
static const maptile_alloc_t MEM = { mem_big, mem_fast, heap_caps_free };

/* ---- archives ---- */

/* mapgrid.h's io: a piece opened by name, on the volume it was found on. */
/* A grid volume: the storage id, with GRID_IN_MAPS set for pieces under
 * the volume's maps/ folder rather than its root (the root is still read,
 * for cards set up before maps/). */
#define GRID_IN_MAPS 0x80u
#define MAPS_DIR     "maps"

static void *grid_open(void *ctx, uint8_t vol, const char *path)
{
    (void)ctx;
    const int drv = storage_ff_drive((storage_id_t)(vol & ~GRID_IN_MAPS));
    if (drv < 0) return NULL;
    if (!(vol & GRID_IN_MAPS)) return ffread_open(drv, path);
    char full[96];
    snprintf(full, sizeof(full), MAPS_DIR "/%s", path);
    return ffread_open(drv, full);
}

static void grid_close(void *ctx, void *file)
{
    (void)ctx;
    ffread_close(file);
}

/* The grid's table, in PSRAM: some tens of KB (0075). */
static mapgrid_t *grid(void)
{
    if (!s_set.grid) {
        mapgrid_t *g = heap_caps_calloc(1, sizeof(*g), MALLOC_CAP_SPIRAM);
        if (!g) return NULL;
        const mapgrid_io_t io = { grid_open, grid_close, ffread_read, MEM, NULL };
        mapgrid_init(g, &io);
        s_set.grid = g;
    }
    return s_set.grid;
}

/* The pieces in <root>8/<x>/ (mapgrid.h: a folder per column). */
static void scan_grid(uint8_t vol, const char *root)
{
    mapgrid_t *g = grid();
    if (!g) return;
    char dir[40];   /* root (under 24) and "8" */
    snprintf(dir, sizeof(dir), "%s%d", root, MAPGRID_Z);
    FF_DIR d, c;
    FILINFO fi, ci;
    if (f_opendir(&d, dir) != FR_OK) return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (!(fi.fattrib & AM_DIR)) continue;
        char col[56];   /* dir, "/", 8 */
        snprintf(col, sizeof(col), "%s/%.8s", dir, fi.fname);
        if (f_opendir(&c, col) != FR_OK) continue;
        while (f_readdir(&c, &ci) == FR_OK && ci.fname[0])
            if (!(ci.fattrib & AM_DIR)) mapgrid_add_name(g, vol, ci.fname, false);
        f_closedir(&c);
    }
    f_closedir(&d);
}

/* One folder's grid pieces by name, in 8/<x>/ or flat, and every other
 * *.pmtiles in it opened. sub is "" for the root or "maps/". */
static void scan_folder(storage_id_t id, int drv, const char *sub, uint8_t vol)
{
    char root[24];   /* "%d:/" for any int: GCC checks the full range */
    snprintf(root, sizeof(root), "%d:/%s", drv, sub);
    FF_DIR d;
    FILINFO fi;
    scan_grid(vol, root);
    if (f_opendir(&d, root) != FR_OK) return;
    while (f_readdir(&d, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_DIR) continue;
        const size_t n = strlen(fi.fname);
        if (n < 9 || strcasecmp(fi.fname + n - 8, ".pmtiles") != 0) continue;
        mapgrid_t *g = grid();
        if (g && mapgrid_add_name(g, vol, fi.fname, true)) continue;    /* a piece, flat */
        if (s_set.n >= MAPSET_MAX) {
            ESP_LOGW(TAG, "%s: left out, %d archives already open", fi.fname, MAPSET_MAX);
            continue;
        }
        const int i = s_set.n;
        char path[300];
        snprintf(path, sizeof(path), "%s%s", sub, fi.fname);
        s_file[i] = ffread_open(drv, path);
        if (!s_file[i]) { ESP_LOGW(TAG, "%s: will not open", fi.fname); continue; }
        const pmt_err_t e = maparchive_open(&s_arc[i], ffread_read, s_file[i], &MEM);
        if (e != PMT_OK) {
            ESP_LOGW(TAG, "%s: %s", fi.fname, pmt_strerror(e));
            maparchive_close(&s_arc[i]);
            ffread_close(s_file[i]);
            s_file[i] = NULL;
            continue;
        }
        const pmt_header_t *h = &s_arc[i].pmt.hdr;
        ESP_LOGI(TAG, "%s %s: %.1f MB, z%u-%u, %.2f..%.2f E, %.2f..%.2f N, dated %u",
                 storage_label(id), path, ffread_size(s_file[i]) / 1048576.0,
                 h->min_zoom, h->max_zoom, h->min_lon_e7 / 1e7, h->max_lon_e7 / 1e7,
                 h->min_lat_e7 / 1e7, h->max_lat_e7 / 1e7,
                 (unsigned)mapset_name_date(fi.fname));
        /* Newest first, by the date in the name; none is oldest (0053). */
        mapset_add_dated(&s_set, &s_arc[i], mapset_name_date(fi.fname));
    }
    f_closedir(&d);
}

/* A volume's maps: its maps/ folder first, then its root, where the
 * world file and cards from before maps/ keep theirs. */
static void scan_volume(storage_id_t id)
{
    const int drv = storage_ff_drive(id);
    if (drv < 0) return;
    scan_folder(id, drv, MAPS_DIR "/", (uint8_t)(id | GRID_IN_MAPS));
    scan_folder(id, drv, "", (uint8_t)id);
}

/* The view's draw callback: every tile through the source chain. The
 * render task calls tilesrc_draw() itself, through mapview_take(), so
 * this is mapview_step()'s and unused here. */
static tile_state_t src_draw(void *ctx, tile_id_t id, uint16_t *px, int split)
{
    (void)ctx;
    return tilesrc_draw(&s_src, &s_render, id, px, split, NULL);
}

/* ---- drawing ---- */

/* NMEA sentences a minute from the receiver, over the last ten seconds;
 * -1 until there have been ten (0024). A count since boot only ever
 * grows and says nothing at a glance; a rate says the receiver is
 * talking, and how much -- about 800 a minute is normal here, 0 is a
 * receiver that is not. */
static int s_sent_per_min = -1;

static void sentence_rate(void)
{
    static int64_t at;
    static uint32_t was;
    const int64_t now = esp_timer_get_time();
    const uint32_t n = gnss_sentences();
    if (!at) { at = now; was = n; return; }
    if (now - at < 10000000) return;
    s_sent_per_min = (int)((uint64_t)(n - was) * 60000000ULL / (uint64_t)(now - at));
    at = now;
    was = n;
}

/* 0060: the gauge came up (lowbatt_step()'s, 0048); set in app_main. */
static bool s_batt;

/* src: defeatist-music-player-for-m5tab5 ui.c C_BATT_CHG, C_BATT_LOW
 * (its C_FILL) and C_ICON_OFF; plain is this bar's own white. */
#define COL_BATT_CHG    RGB(0x4C, 0xC0, 0x5E)
#define COL_BATT_LOW    RGB(0xD1, 0x3B, 0x2C)
#define COL_BATT_NONE   RGB(0x55, 0x55, 0x55)

static void draw_status(const gnss_fix_t *fix, int pending)
{
    /* With a target, where it is goes first: the rest of the line is
     * longer than the screen and is cut at the right (0017). */
    /* 0030: where you are in words leads, as the original's: the one
     * part of the bar worth reading at a glance. */
    /* Static: with the place, past CLAUDE.md's few hundred bytes of stack.
     * 0062: the words in them translated, so the pieces are built first
     * (a sentence of three bytes a character in CJK, hence the sizes). */
    static char nav[96], line[640], place[4 * MAPLABEL_TEXT_MAX + 8], check[160];
    static char est[160], sats[64], extra[64];
    nav[0] = '\0';
    if (gnss_coarse(fix)) wp_target_text_tr(&s_wp, fix->lat, fix->lon, i18n_get, nav, sizeof(nav));
    if (!gnss_coarse(fix) || !places_text(&s_places, place, sizeof(place))) place[0] = '\0';
    /* 0033: what the checks hold, named, as the original's "CHECK:" --
     * ahead of the numbers, since the line is cut at the right. */
    {
        char names[128];
        trust_text_tr(&s_trust, i18n_get, names, sizeof(names));
        if (gnss_coarse(fix) && names[0]) {
            snprintf(check, sizeof(check) - 3, _("CHECK: %s"), names);
            strcat(check, "   ");
        } else {
            check[0] = '\0';
        }
    }
    const int in_view = fix->cons[0].visible + fix->cons[1].visible + fix->cons[2].visible +
                        fix->cons[3].visible;
    const char *online = s_online ? _("online") : _("offline");
    if (pending) snprintf(extra, sizeof(extra), "   %s", _("drawing"));
    else extra[0] = '\0';
    if (s_estimated) {
        /* 0035: named for what it is, as the original's: a coordinate with
         * no qualifier reads as a fix, and this can be a hundred metres
         * out and will not improve by waiting. */
        snprintf(est, sizeof(est), _p("WIFI ESTIMATE ~%.0f m from %d access points", s_est_used),
                 s_est_acc, s_est_used);
        snprintf(sats, sizeof(sats), _p("no GNSS, %d sats in view", in_view), in_view);
        snprintf(line, sizeof(line), "%s%s%s   %.5f %c  %.5f %c   %s   %s",
                 place, place[0] ? "   " : "", est,
                 fabs(fix->lat), fix->lat < 0 ? 'S' : 'N',
                 fabs(fix->lon), fix->lon < 0 ? 'W' : 'E',
                 sats, online);
    } else if (gnss_coarse(fix)) {
        /* z, HDOP, km/h and the Z of UTC are the same in every language. */
        snprintf(sats, sizeof(sats), _p("%d sats", fix->sats), fix->sats);
        snprintf(line, sizeof(line), "%s%s%s%s%s%.5f %c  %.5f %c   z%d   %s   HDOP %.1f   %.0f km/h   %.6sZ   %s%s",
                 place, place[0] ? "   " : "", nav, nav[0] ? "   " : "", check,
                 fabs(fix->lat), fix->lat < 0 ? 'S' : 'N',
                 fabs(fix->lon), fix->lon < 0 ? 'W' : 'E',
                 VIEW_ZOOM, sats, fix->hdop, fix->speed_kmh, fix->utc,
                 online, extra);
    } else {
        char rate[64];   /* GCC sizes %d for any int; the words translated */
        if (s_sent_per_min < 0) snprintf(rate, sizeof(rate), "%s", _("listening"));
        else snprintf(rate, sizeof(rate), _p("%d sentences/min", s_sent_per_min), s_sent_per_min);
        snprintf(sats, sizeof(sats), _p("%d sats in view", in_view), in_view);
        snprintf(line, sizeof(line), "%s   %s   %s   %s%s",
                 _("waiting for a fix"), rate, sats, online, extra);
    }
    /* src: original/README.md: amber for a questionable fix, red when
     * several checks fail together. The original's green for a normal
     * fix is not taken: the bar here has been black from 0005. */
    /* src: original/README.md: amber for a Wi-Fi estimate too. */
    const uint16_t bg = !gnss_coarse(fix) ? COL_STATUS_BG
                      : s_estimated ? COL_TRUST_ODD
                      : s_trust.level == TRUST_BAD ? COL_TRUST_BAD
                      : s_trust.level == TRUST_ODD ? COL_TRUST_ODD : COL_STATUS_BG;
    gfx_fill_rect(0, 0, gfx_w(), STATUS_H, bg);
    const int ty = (STATUS_H - GFX_GLYPH_H(TEXT_SCALE)) / 2;
    /* 0060: the battery at the right end, as Defeatist's status line has
     * it, drawn first so the rest stops short of it. Its colours are for
     * the black bar; on the amber or red of a doubtful fix they would not
     * read, and it is white there. */
    int right = gfx_w() - 10;
    if (s_batt) {
        char batt[48];
        const batttext_kind_t k = batttext_tr(battery_pct(), battery_charging(), battery_external(),
                                              i18n_get, batt, sizeof(batt));
        const uint16_t c = bg != COL_STATUS_BG ? COL_STATUS_FG
                         : k == BATTTEXT_CHARGE ? COL_BATT_CHG
                         : k == BATTTEXT_LOW ? COL_BATT_LOW
                         : k == BATTTEXT_NONE ? COL_BATT_NONE : COL_STATUS_FG;
        const int bw = gfx_text_w(batt, TEXT_SCALE);
        gfx_draw_text(right - bw, ty, batt, TEXT_SCALE, bw + TEXT_SCALE, c);
        right -= bw + gfx_text_w("   ", TEXT_SCALE);
    }
    gfx_draw_text(10, ty, line, TEXT_SCALE, right - 10,
                  gnss_coarse(fix) ? COL_STATUS_FG : COL_WAIT);
}

/* ---- the world, at boot (0020) ---- */

/* Tile z0/0/0, fetched when the firmware was built (tools/
 * fetch_worldtile.py, main/CMakeLists.txt) and embedded; empty when the
 * build could not fetch it. */
extern const uint8_t world_z0_start[] asm("_binary_world_z0_mvt_gz_start");
extern const uint8_t world_z0_end[]   asm("_binary_world_z0_mvt_gz_end");

/* The world drawn, in a buffer of its own: on the screen from boot until
 * the map has something of its own to show where it is placed -- the
 * last known position's tiles, or the fix's -- then freed (0021). NULL
 * once freed, or if there is no world. */
static uint16_t *s_world;

static void world_draw(void)
{
    const size_t len = (size_t)(world_z0_end - world_z0_start);
    if (len == 0) {
        ESP_LOGI(TAG, "world: none embedded (the build could not fetch it)");
        return;
    }
    uint16_t *px = heap_caps_malloc((size_t)SUBTILE_PX * SUBTILE_PX * sizeof(uint16_t),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!px) {
        ESP_LOGW(TAG, "world: no PSRAM for it");
        return;
    }
    const int64_t t0 = esp_timer_get_time();
    const tile_state_t t = worldtile_draw(&s_render, world_z0_start, len, px);
    if (t != TILE_READY) {
        ESP_LOGW(TAG, "world: %u bytes embedded, but it would not draw", (unsigned)len);
        heap_caps_free(px);
        return;
    }
    s_world = px;
    ESP_LOGI(TAG, "world: %u bytes, %u inflated, drawn in %u ms", (unsigned)len,
             (unsigned)s_render.last_inflated,
             (unsigned)((esp_timer_get_time() - t0) / 1000));
}

/* A boot message: over the world when there is one, with a band behind
 * the words so they read over land and sea alike; on black otherwise. */
static void draw_message(const char *a, const char *b)
{
    if (s_world) {
        worldtile_compose(s_world, SUBTILE_PX, gfx_fb(), gfx_w(), gfx_h(), gfx_w());
        gfx_fill_rect(0, gfx_h() / 2 - 60, gfx_w(), 110, COL_STATUS_BG);
    } else {
        gfx_fill_rect(0, 0, gfx_w(), gfx_h(), COL_STATUS_BG);
    }
    gfx_draw_text(40, gfx_h() / 2 - 40, a, 3, gfx_w() - 80, COL_STATUS_FG);
    if (b) gfx_draw_text(40, gfx_h() / 2 + 10, b, 2, gfx_w() - 80, COL_WAIT);
    gfx_blit(0, gfx_h());
}

/* ---- the setup box ---- */

static void setup_note(const char *msg)
{
    snprintf(s_setup_note, sizeof(s_setup_note), "%s", msg);
    s_setup_note_until = esp_timer_get_time() + SETUP_NOTE_US;
    ESP_LOGI(TAG, "setup: %s", msg);
}

static void setup_box_rect(int *x, int *y, int *w, int *h)
{
    *x = SETUP_MARGIN;
    *w = gfx_w() - 2 * SETUP_MARGIN;
    *h = SETUP_H;
    /* Above the button row's touch zone (0016), not over it. */
    *y = ui_map_bottom(gfx_h()) - SETUP_H - 10;
}

/* What the box says, three lines; false when there is no box. The SSIDs
 * are the portal's copies, never borrowed (portal.h). */
static bool setup_lines(char a[SETUP_A_N], char b[SETUP_B_N], char c[SETUP_A_N])
{
    a[0] = b[0] = c[0] = '\0';
    const setup_t st = s_setup;
    if (st == SETUP_IMPORT) {
        snprintf(a, SETUP_A_N, "%s", _("Wi-Fi: reading M5Launcher's saved networks"));
        return true;
    }
    if (st == SETUP_WANT) {
        snprintf(a, SETUP_A_N, "%s", _("Wi-Fi setup: starting the radio"));
        return true;
    }
    if (st == SETUP_ACTIVE) {
        portal_state_t ps;
        portal_state(&ps);
        switch (ps.status) {
        case PORTAL_OFF:
        case PORTAL_STARTING:
            snprintf(a, SETUP_A_N, "%s", _("Wi-Fi setup: looking for networks"));
            break;
        case PORTAL_TRYING:
            snprintf(a, SETUP_A_N, _("Wi-Fi setup: trying %s"), ps.last_ssid);
            snprintf(b, SETUP_B_N, "%s", _("This takes up to fifteen seconds."));
            break;
        case PORTAL_SAVED:
            snprintf(a, SETUP_A_N, _("Wi-Fi setup: saved %s"), ps.last_ssid);
            break;
        default: {
            /* 0062: the line in pieces, each a sentence of its own to
             * translate; "   " between them, as before. */
            char left[48], phones[64];
            snprintf(a, SETUP_A_N, _("Wi-Fi setup: on a phone, join the network %s"), ps.ap_ssid);
            snprintf(left, sizeof(left), _("%u:%02u left"), ps.seconds_left / 60u, ps.seconds_left % 60u);
            if (ps.status == PORTAL_FAILED) {
                snprintf(b, SETUP_B_N - sizeof(left) - 3,
                         _("That did not work for %s. Try again on the phone."), ps.last_ssid);
            } else {
                snprintf(b, SETUP_B_N - sizeof(left) - sizeof(phones) - 6,
                         _("Open http://%s/ if no page appears."), ps.url_ip);
                snprintf(phones, sizeof(phones), _p("%u phones joined", ps.clients), ps.clients);
                strcat(b, "   ");
                strcat(b, phones);
            }
            strcat(b, "   ");
            strcat(b, left);
            break;
        }
        }
        snprintf(c, SETUP_A_N, "%s", _("Tap here to close Wi-Fi setup"));   /* the button sits at its right */
        return true;
    }
    if (s_setup_note[0] && esp_timer_get_time() < s_setup_note_until) {
        snprintf(a, SETUP_A_N, "%s", s_setup_note);
        return true;
    }
    return false;
}

static void draw_setup(void)
{
    /* Statics: past CLAUDE.md's few hundred on a stack. */
    static char a[SETUP_A_N], b[SETUP_B_N], c[SETUP_A_N];
    if (!setup_lines(a, b, c)) return;
    int x, y, w, h;
    setup_box_rect(&x, &y, &w, &h);
    gfx_fill_rect(x, y, w, h, COL_SETUP_EDGE);
    gfx_fill_rect(x + 2, y + 2, w - 4, h - 4, COL_SETUP_BG);
    const int tx = x + SETUP_PAD, tw = w - 2 * SETUP_PAD;
    gfx_draw_text(tx, y + SETUP_PAD, a, TEXT_SCALE, tw, COL_STATUS_FG);
    if (b[0]) gfx_draw_text(tx, y + SETUP_PAD + SETUP_LINE, b, TEXT_SCALE, tw, COL_STATUS_FG);
    if (c[0]) gfx_draw_text(tx, y + SETUP_PAD + 2 * SETUP_LINE, c, TEXT_SCALE, tw, COL_WAIT);
}

/* ---- saved points (0017) ---- */

/* The original's WP_PATH was /waypoints.bin. Not .bin here (0022):
 * M5Launcher lists every .bin on the card as firmware to install, and
 * this runs under it. And dotted and FAT-hidden (0023), as defeatist's
 * .defeatist.dat: an undotted file in the root is the first thing anyone
 * sees on plugging the card into a computer. Contents unchanged; the
 * older names are renamed to this on first read (file_adopt()). */
#define WP_PATH     STORAGE_SD_MOUNT "/.aimless.waypoints.dat"
#define WP_TMP      STORAGE_SD_MOUNT "/.aimless.waypoints.tmp"
#define WP_OLD      STORAGE_SD_MOUNT "/waypoints.bin"   /* the original's */
#define WP_0022     STORAGE_SD_MOUNT "/waypoints.dat"   /* 0022's */

/* If `path` is not on the card and an older name `old` is, rename the
 * one to the other -- same bytes, a name M5Launcher will not offer to
 * flash -- and hide it (0022, 0023). A directory is adopted the same
 * way. */
static void file_adopt(const char *old, const char *path)
{
    struct stat st;
    if (stat(path, &st) == 0 || stat(old, &st) != 0) return;
    if (rename(old, path) == 0) {
        storage_mark_hidden(path);
        ESP_LOGI(TAG, "renamed %s to %s", old, path);
    } else {
        ESP_LOGW(TAG, "could not rename %s to %s", old, path);
    }
}

static uint8_t s_wp_file[WP_FILE_MAX];

static void wp_read(void)
{
    wp_init(&s_wp);
    file_adopt(WP_OLD, WP_PATH);
    file_adopt(WP_0022, WP_PATH);
    FILE *f = fopen(WP_PATH, "rb");
    if (!f) return;
    const size_t n = fread(s_wp_file, 1, sizeof(s_wp_file), f);
    fclose(f);
    ESP_LOGI(TAG, "saved points: %d", wp_load(&s_wp, s_wp_file, n));
}

/* Written whole, to a second file renamed over the first, so a power cut
 * mid-write leaves the old list rather than half a new one. FatFs will
 * not rename over a file, so the old one goes first; a cut between the
 * two leaves the new list in waypoints.tmp, which is not lost, only not
 * read. */
static void wp_write(void)
{
    const size_t n = wp_save(&s_wp, s_wp_file, sizeof(s_wp_file));
    FILE *f = fopen(WP_TMP, "wb");
    if (!f) { ESP_LOGW(TAG, "saved points: cannot write the card"); return; }
    const bool ok = fwrite(s_wp_file, 1, n, f) == n;
    if (fclose(f) != 0 || !ok) { ESP_LOGW(TAG, "saved points: write failed"); return; }
    remove(WP_PATH);
    if (rename(WP_TMP, WP_PATH) != 0) {
        ESP_LOGW(TAG, "saved points: rename failed");
        return;
    }
    /* After the rename: the attribute goes with the name (storage.h). */
    storage_mark_hidden(WP_PATH);
    ESP_LOGI(TAG, "saved points: wrote %d", s_wp.n);
}

/* Seconds since 1970 from RMC's date and time, or the clock, for the
 * name a point gets; 0 when neither is known. src: the days-from-civil
 * algorithm, Howard Hinnant, "chrono-Compatible Low-Level Date
 * Algorithms". */
static int64_t utc_now(const gnss_fix_t *fix)
{
    int y, m, d;
    double min;
    if (fix->status == 'A' && sun_from_nmea(fix->date, fix->utc, &y, &m, &d, &min)) {
        y -= m <= 2;
        const int64_t era = (y >= 0 ? y : y - 399) / 400;
        const int64_t yoe = y - era * 400;
        const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return (era * 146097 + doe - 719468) * 86400 + (int64_t)(min * 60.0);
    }
    return wifi_ntp_synced() ? (int64_t)time(NULL) : 0;
}

/* ---- the last known position (0021) ---- */

/* The original's LASTFIX_PATH was /lastfix.bin; this name for the
 * reasons WP_PATH gives (0022, 0023). */
#define LASTFIX_PATH    STORAGE_SD_MOUNT "/.aimless.lastfix.dat"
#define LASTFIX_OLD     STORAGE_SD_MOUNT "/lastfix.bin"     /* the original's */
#define LASTFIX_0022    STORAGE_SD_MOUNT "/lastfix.dat"     /* 0022's */
/* src: original/tab5_map.cpp: written on a good fix at most every ten
 * minutes -- a boot position does not need to be fresher, and the card
 * does not need the writes. */
#define LASTFIX_EVERY_US (600 * 1000000LL)

static bool lastfix_read(double *lat, double *lon)
{
    file_adopt(LASTFIX_OLD, LASTFIX_PATH);
    file_adopt(LASTFIX_0022, LASTFIX_PATH);
    FILE *f = fopen(LASTFIX_PATH, "rb");
    if (!f) return false;
    uint8_t b[LASTFIX_BYTES];
    const size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    return lastfix_decode(b, n, lat, lon);
}

static void lastfix_write(const gnss_fix_t *fix)
{
    uint8_t b[LASTFIX_BYTES];
    lastfix_encode(fix->lat, fix->lon, utc_now(fix), b);
    FILE *f = fopen(LASTFIX_PATH, "wb");
    if (!f) return;
    const bool ok = fwrite(b, 1, sizeof(b), f) == sizeof(b);
    if (fclose(f) != 0 || !ok) {
        ESP_LOGW(TAG, "last position: write failed");
        return;
    }
    /* Every time: FatFs resets a file's attributes when it is opened for
     * writing over. */
    storage_mark_hidden(LASTFIX_PATH);
}

static void lastfix_keep(const gnss_fix_t *fix)
{
    static int64_t last;
    const int64_t now = esp_timer_get_time();
    if (!gnss_fine(fix) || (last && now - last < LASTFIX_EVERY_US)) return;
    last = now;
    lastfix_write(fix);
}

/* ---- 0048: a power off on a flat pack ----
 *
 * Defeatist's guard (player.c, LOWBATT_*): on the pack -- not on external
 * power, not charging, a level read -- and under LOWBATT_MV for
 * LOWBATT_HOLD_MS without a break, the map says so, keeps where it is,
 * and ends asking for a power off. The hold rides out the dips a radio's
 * transmit pulls; 6.3 V on the two-cell pack is about where the PMS150
 * would cut it anyway, without the card closed. The box's power off is
 * the launcher's (standalone.c here, or Avoidant's). */
#define LOWBATT_MV       (6300)
#define LOWBATT_HOLD_MS  (30000)
#define LOWBATT_NOTICE_MS (4000)
#define LOWBATT_EVERY_US (1000000LL)

void feckless_box_end_wish(uint32_t wish);     /* the box section's */
#define BOX_WISH_POWER_OFF (1)                 /* feckless_box_calls.h's FECKLESS_BOX_WISH_POWER_OFF */

static void lowbatt_step(const gnss_fix_t *fix)
{
    static int64_t last, low_since;
    if (!s_batt) return;
    const int64_t now = esp_timer_get_time();
    if (last && now - last < LOWBATT_EVERY_US) return;
    last = now;
    const int mv = battery_mv();
    const bool on_pack = mv > 0 && !battery_external() && !battery_charging() && battery_pct() >= 0;
    if (!on_pack || mv >= LOWBATT_MV) {
        low_since = 0;
        return;
    }
    if (!low_since) {
        low_since = now;
        ESP_LOGW(TAG, "battery low: %d mV, %d%%", mv, battery_pct());
        return;
    }
    if (now - low_since < (int64_t)LOWBATT_HOLD_MS * 1000) return;
    ESP_LOGW(TAG, "battery flat: %d mV for %d s; powering off", mv, LOWBATT_HOLD_MS / 1000);
    draw_message(_("Battery flat"), _("Powering off. Charge the Tab5 to go on."));
    if (gnss_fine(fix)) lastfix_write(fix);
    vTaskDelay(pdMS_TO_TICKS(LOWBATT_NOTICE_MS));
    feckless_box_end_wish(BOX_WISH_POWER_OFF);
    esp_restart();
}

/* ---- AssistNow Autonomous (0028) ---- */

/* The original's AOP_PATH was /aopdb.bin; this name for the reasons
 * WP_PATH gives (0022, 0023). */
#define AOP_PATH    STORAGE_SD_MOUNT "/.aimless.aopdb.dat"
#define AOP_TMP     STORAGE_SD_MOUNT "/.aimless.aopdb.tmp"
#define AOP_OLD     STORAGE_SD_MOUNT "/aopdb.bin"       /* the original's */
/* src: original aopSaveTask(), 8192 with Arduino's Print in it; the
 * buffers here are on the heap and this calls stdio and the UART. */
#define AOP_STACK   (4096)

static volatile bool s_aop_busy;
static volatile bool s_aop_pushed;      /* a database went in this boot */
static volatile int  s_aop_age_h = -1;  /* its age, whole hours; -1 unknown */
static uint32_t      s_aop_saved_ms;
static int64_t       s_aop_utc;         /* the time to stamp the next save */

/* Push the saved database back, if it is fresh enough
 * (original aopRestore()). */
static void aop_restore(void)
{
    file_adopt(AOP_OLD, AOP_PATH);
    FILE *f = fopen(AOP_PATH, "rb");
    if (!f) { ESP_LOGI(TAG, "aop: no saved database"); return; }
    uint8_t head[AOP_HEAD_BYTES];
    uint32_t bytes;
    int64_t written;
    if (fread(head, 1, sizeof(head), f) != sizeof(head) ||
        !aop_head_decode(head, sizeof(head), &bytes, &written)) {
        ESP_LOGW(TAG, "aop: saved database not recognised; not using it");
        fclose(f);
        return;
    }
    /* The clock is rarely set this early -- no fix, no SNTP yet -- so
     * this is usually "age unknown", and pushed anyway, as the original
     * did: the receiver checks what it is given. */
    double age_h;
    const aop_age_t age = aop_age(written, wifi_ntp_synced() ? (int64_t)time(NULL) : 0, &age_h);
    if (age == AOP_STALE) {
        ESP_LOGI(TAG, "aop: saved database is %.1f h old, past %d h; not using it",
                 age_h, AOP_MAX_AGE_H);
        fclose(f);
        return;
    }
    uint8_t *buf = malloc(bytes);
    const bool ok = buf && fread(buf, 1, bytes, f) == bytes;
    fclose(f);
    if (ok) {
        if (age == AOP_FRESH)
            ESP_LOGI(TAG, "aop: saved database %.1f h old, %u bytes", age_h, (unsigned)bytes);
        else
            ESP_LOGI(TAG, "aop: saved database %u bytes, age unknown", (unsigned)bytes);
        if (gnss_dbd_write(buf, bytes)) {
            s_aop_age_h = age == AOP_FRESH ? (int)age_h : -1;
            s_aop_pushed = true;
        }
    } else {
        ESP_LOGW(TAG, "aop: saved database unreadable");
    }
    free(buf);
}

/* At boot, on its own task, so the receiver's 1.5 s to answer and the
 * push do not hold up the screen. In this order deliberately (original
 * setup()): ack-aiding is set with AOP and the push wants it, and
 * assistance is worth most before the search has got far. */
static void aop_boot_task(void *arg)
{
    (void)arg;
    /* src: original setup(): let the module finish talking after reset. */
    vTaskDelay(pdMS_TO_TICKS(200));
    gnss_enable_aop();
    aop_restore();
    vTaskDelete(NULL);
}

/* Poll the database and write it, to a second file renamed over the
 * first so a cut write cannot leave half a database that looks whole
 * (original aopSave()). On its own task: the poll can take 8 s. */
static void aop_save_task(void *arg)
{
    (void)arg;
    uint8_t *buf = malloc(AOP_CAP);
    const size_t n = buf ? gnss_dbd_read(buf, AOP_CAP) : 0;
    bool ok = false;
    if (n) {
        uint8_t head[AOP_HEAD_BYTES];
        aop_head_encode((uint32_t)n, s_aop_utc, head);
        FILE *f = fopen(AOP_TMP, "wb");
        if (f) {
            ok = fwrite(head, 1, sizeof(head), f) == sizeof(head) && fwrite(buf, 1, n, f) == n;
            if (fclose(f) != 0) ok = false;
            if (ok) {
                remove(AOP_PATH);       /* FatFs will not rename over a file */
                ok = rename(AOP_TMP, AOP_PATH) == 0;
                if (ok) storage_mark_hidden(AOP_PATH);
            } else {
                remove(AOP_TMP);
            }
        }
        ESP_LOGI(TAG, "aop: %s database, %u bytes", ok ? "saved" : "could not save", (unsigned)n);
    }
    free(buf);
    s_aop_busy = false;
    vTaskDelete(NULL);
}

static void aop_keep(const gnss_fix_t *fix)
{
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (!aop_save_due(gnss_fine(fix), s_aop_busy, now, s_aop_saved_ms)) return;
    /* Stamped before the attempt, so a receiver that never answers is
     * asked again in thirty minutes, not on the next turn of the loop. */
    s_aop_saved_ms = now ? now : 1;
    s_aop_utc = utc_now(fix);
    s_aop_busy = true;
    /* src: original aopMaintain(): low priority on the reader's core; the
     * reader must keep draining the UART for the poll to see anything. */
    if (xTaskCreatePinnedToCore(aop_save_task, "aopsave", AOP_STACK, NULL, 1, NULL, 0) != pdPASS) {
        s_aop_busy = false;
        ESP_LOGW(TAG, "aop: could not start the save");
    }
}

/* Time to first fix from when the receiver was started, with what
 * assistance went in -- a TTFF means nothing without knowing which case
 * produced it (original ttffReport()). */
static void ttff_report(const gnss_fix_t *fix)
{
    static bool coarse, fine;
    if (fine) return;
    const uint32_t t0 = gnss_start_ms();
    char how[40];
    if (!s_aop_pushed) snprintf(how, sizeof(how), "no assistance");
    else if (s_aop_age_h < 0) snprintf(how, sizeof(how), "assisted, age unknown");
    else snprintf(how, sizeof(how), "assisted, %d h old", (int)s_aop_age_h);
    if (!coarse && gnss_coarse(fix)) {
        coarse = true;
        ESP_LOGI(TAG, "first fix %.1f s after the receiver started (%s), %d sats",
                 (double)(int32_t)(gnss_first_coarse_ms() - t0) / 1000.0, how, fix->sats);
    }
    if (coarse && gnss_fine(fix)) {
        fine = true;
        ESP_LOGI(TAG, "3D fix, HDOP %.1f, %.1f s after the receiver started (%s)", fix->hdop,
                 (double)(int32_t)(gnss_first_fine_ms() - t0) / 1000.0, how);
    }
}

/* ---- the button row and the settings panel (0016) ---- */

/* src: original/tab5_map.cpp drawFooter() and setRowText()'s colours. */
#define COL_BTN         RGB(70, 70, 70)
#define COL_BTN_LIT     RGB(150, 60, 30)    /* recentre: noticed across a dashboard */
#define COL_BTN_EDGE    RGB(255, 255, 255)
#define COL_PANEL_BG    RGB(20, 20, 26)
#define COL_ROW_BG      RGB(45, 45, 55)
#define COL_CHIP_AUTO   RGB(60, 90, 60)     /* at its automatic default */
#define COL_CHIP_SET    RGB(60, 80, 110)    /* held by hand */
#define COL_CHIP_NET    RGB(40, 70, 150)
#define COL_NOTE        RGB(190, 190, 190)
#define COL_DIM         RGB(128, 128, 128)

/* A box: a white edge two pixels wide round a fill. The original's were
 * rounded; gfx has no rounded rectangle and this is not the place to
 * add one. */
static void box(int x, int y, int w, int h, uint16_t fill, uint16_t edge)
{
    gfx_fill_rect(x, y, w, h, edge);
    gfx_fill_rect(x + 2, y + 2, w - 4, h - 4, fill);
}

static void text_centred(int cx, int cy, const char *s, int max_w, uint16_t c)
{
    int tw = gfx_text_w(s, TEXT_SCALE);
    if (tw > max_w) tw = max_w;
    gfx_draw_text(cx - tw / 2, cy - GFX_GLYPH_H(TEXT_SCALE) / 2, s, TEXT_SCALE, max_w, c);
}

/* src: original drawFooter(): green once held, orange while armed. */
#define COL_CACHE_HELD  RGB(30, 90, 50)
#define COL_CACHE_ARMED RGB(255, 165, 0)
/* src: original handleTouch(): a second tap within 5 s starts it. */
#define AREA_CONFIRM_US (5 * 1000000LL)

/* Where the square would be: the grid's middle tile, as the original's
 * prefetch_centre() -- the grid rather than the fix, so it works if the
 * fix has dropped for a moment. False before the grid is placed. */
static bool area_centre(int32_t *cx, int32_t *cy, double *lat)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool placed = s_view.grid.initialised;
    const tile_id_t o = s_view.grid.origin;
    xSemaphoreGive(s_lock);
    if (!placed) return false;
    const int32_t n = 1 << VIEW_ZOOM;
    *cx = ((o.x + GRID_N / 2) % n + n) % n;
    *cy = o.y + GRID_N / 2;
    double lon;
    const merc_pt_t mid = { *cx + 0.5, *cy + 0.5, VIEW_ZOOM };
    merc_to_ll(mid, lat, &lon);
    return true;
}

/* For the button: busy and how far, held offline already, and how wide
 * the square is. "Held" asks every archive's header about 250 tiles, so
 * it is memoised for 2 s, as the original's held_memo. */
/* u-errant-0020: the footer button is the map download now; the area
 * fill stays, without a button of its own. */
__attribute__((unused)) static void area_state(bool *busy, int *pct, bool *held, double *km)
{
    static int64_t memo_at;
    static bool memo_held;
    static double memo_km = 27.0;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *busy = s_area.active;
    *pct = area_progress(&s_area);
    xSemaphoreGive(s_lock);
    const int64_t now = esp_timer_get_time();
    if (!*busy && (!memo_at || now - memo_at > 2000000)) {
        int32_t cx, cy;
        double lat;
        memo_held = false;
        if (area_centre(&cx, &cy, &lat)) {
            memo_held = area_pending(&s_set, VIEW_ZOOM, cx, cy) == 0;
            /* The square's width at this latitude; the original used a
             * fixed cos 42 (0.74). src: the equator, 40075 km. */
            memo_km = (2 * AREA_RADIUS + 1) * 40075.0 * cos(lat * M_PI / 180.0) /
                      (double)(1 << VIEW_ZOOM);
        }
        memo_at = now;
    }
    *held = !*busy && memo_held;
    *km = memo_km;
}

static void setup_want(bool apply);    /* below, with the rest of setup */

/* The cache button, as the original's handleTouch(). */
__attribute__((unused)) static void area_tap(void)
{
    bool busy, held;
    int pct;
    double km;
    area_state(&busy, &pct, &held, &km);
    if (busy) return;
    if (held) {
        ESP_LOGI(TAG, "area: already offline on the card");
        return;
    }
    if (!s_online) {
        /* Checked after "held": with the area on the card there is
         * nothing to download, and asking for a network to get it would
         * be solving a problem nobody has. */
        if (s_setup == SETUP_NONE) {
            ESP_LOGI(TAG, "setup: asked for by the cache button");
            setup_want(true);
        }
        return;
    }
    const int64_t now = esp_timer_get_time();
    if (now >= s_area_armed_until) {
        s_area_armed_until = now + AREA_CONFIRM_US;
        ESP_LOGI(TAG, "area: tap again within 5 s to fetch %.0f km around here", km);
        return;
    }
    s_area_armed_until = 0;
    int32_t cx, cy;
    double lat;
    if (!area_centre(&cx, &cy, &lat)) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    area_start(&s_area, VIEW_ZOOM, cx, cy);
    xSemaphoreGive(s_lock);
    ESP_LOGI(TAG, "area: %d tiles around %u/%d/%d", area_total(), VIEW_ZOOM, cx, cy);
}

static void draw_footer(void)
{
    for (int i = 0; i < UI_BTN_COUNT; i++) {
        if (!ui_button_present(i)) continue;
        ui_rect_t r;
        ui_button_rect(i, gfx_w(), gfx_h(), &r);
        const char *label = "";
        uint16_t bg = COL_BTN;
        switch (i) {
        case UI_BTN_HOME:
            /* src: original drawFooter(): lit only while the view is
             * somewhere the device is not. */
            label = s_panning ? _("recentre") : _("centred");
            bg = s_panning ? COL_BTN_LIT : COL_BTN;
            break;
        case UI_BTN_PINS: {
            /* src: original drawFooter(): the button names the target
             * while guiding, so the one control that ends guidance also
             * says it is on. */
            static char pl[64];
            const int t = wp_target(&s_wp);
            if (t >= 0) snprintf(pl, sizeof(pl), _("to %s"), s_wp.p[t].name);
            else snprintf(pl, sizeof(pl), _("points (%d)"), s_wp.n);
            label = pl;
            bg = t >= 0 ? COL_BTN_LIT : COL_BTN;
            break;
        }
        case UI_BTN_CACHE: {
            /* u-errant-0020: the maps page -- "around here" onto the card
             * -- in the old cache button's place; its progress while a
             * download runs, the four pieces as one. */
            static char cl[64];
            dlrun_state_t st;
            dlrun_state(&st);
            if (st.phase == DLRUN_RUNNING) {
                const int pct = (int)((st.piece * 100 + (st.total ? st.done * 100 / st.total : 0)) / DLRUN_PIECES);
                snprintf(cl, sizeof(cl), _("maps %d%%"), pct);
            } else {
                snprintf(cl, sizeof(cl), "%s", _("map download"));
            }
            label = cl;
            bg = st.phase == DLRUN_RUNNING ? COL_BTN : net_online() ? COL_CHIP_NET : COL_BTN;
            break;
        }
        case UI_BTN_RX:    label = _("receiver");   break;   /* u-errant-0021 */
        case UI_BTN_SET:   label = _("settings");   break;
        case UI_BTN_SLEEP: label = _("screen off"); break;
        default: break;
        }
        box(r.x, r.y, r.w, r.h, bg, COL_BTN_EDGE);
        text_centred(r.x + r.w / 2, r.y + r.h / 2, label, r.w - 12, COL_STATUS_FG);
    }
}

/* One row's text, as the original's setRowText(): a name, the answer as a
 * chip, and a line saying what the answer means. 0062: sized for the
 * translations, CJK's three bytes a character among them. */
#define ROW_NAME_N      (64)
#define ROW_VALUE_N     (64)
#define ROW_NOTE_N      (192)
static void row_text(int i, char *name, char *value, char *note, uint16_t *chip)
{
    switch (i) {
    case UI_SET_LANG:
        /* 0061: nothing on this row is translated, as Defeatist's language
         * switch (its 6015): someone who lands in a language they cannot
         * read has to be able to get back. The name is the English word,
         * the chip the language in itself, and the note the one a tap
         * goes to, in itself too. */
        snprintf(name, ROW_NAME_N, "%s", same("language"));
        snprintf(value, ROW_VALUE_N, "%s", i18n_lang_name(i18n_lang()));
        snprintf(note, ROW_NOTE_N, "%s %s", same("next:"),
                 i18n_lang_name((i18n_lang_t)((i18n_lang() + 1) % I18N_LANG_COUNT)));
        *chip = COL_CHIP_SET;
        break;
    case UI_SET_THEME:
        snprintf(name, ROW_NAME_N, "%s", _("palette"));
        snprintf(value, ROW_VALUE_N, "%s", s_theme == UI_THEME_DAY ? _("day")
                                : s_theme == UI_THEME_NIGHT ? _("night") : _("auto"));
        /* Whole sentences, not a word put into one: the word's form
         * depends on the sentence in most of the languages. */
        if (s_theme == UI_THEME_AUTO) {
            snprintf(note, ROW_NOTE_N, "%s", s_sun_dark ? _("following the sun - night right now")
                                                        : _("following the sun - day right now"));
            *chip = COL_CHIP_AUTO;
        } else {
            snprintf(note, ROW_NOTE_N, "%s", s_theme == UI_THEME_DAY ? _("held light until you change it")
                                                                     : _("held dark until you change it"));
            *chip = COL_CHIP_SET;
        }
        break;
    case UI_SET_BRIGHT:
        snprintf(name, ROW_NAME_N, "%s", _("brightness"));
        snprintf(value, ROW_VALUE_N, "%s", s_bright == UI_BRIGHT_AUTO ? _("auto")
                                : s_bright == UI_BRIGHT_LOW ? _("low")
                                : s_bright == UI_BRIGHT_MED ? _("medium") : _("high"));
        snprintf(note, ROW_NOTE_N,
                 s_bright == UI_BRIGHT_AUTO ? _("backlight at %d%%, set by the sun") : _("backlight at %d%%"),
                 s_backlight < 0 ? BACKLIGHT_PCT : s_backlight);
        *chip = s_bright == UI_BRIGHT_AUTO ? COL_CHIP_AUTO : COL_CHIP_SET;
        break;
    case UI_SET_LABELS:
        /* src: original/tab5_map.cpp setRowText()'s SET_LABELS, but not
         * "place names": that is the status line's readout, still to come. */
        snprintf(name, ROW_NAME_N, "%s", _("labels"));
        snprintf(value, ROW_VALUE_N, "%s", s_labels ? _("on") : _("off"));
        snprintf(note, ROW_NOTE_N, "%s", _("names drawn over the map - instant either way"));
        *chip = s_labels ? COL_CHIP_SET : COL_BTN;
        break;
    case UI_SET_WIFILOC:
        /* src: original/tab5_map.cpp setRowText()'s SET_WIFILOC. */
        snprintf(name, ROW_NAME_N, "%s", _("wifi positioning"));
        if (!s_wl_ready) snprintf(value, ROW_VALUE_N, "%s", _("no memory"));
        else snprintf(value, ROW_VALUE_N, "%s", s_wl_on ? _("on") : _("off"));
        if (s_estimated)
            snprintf(note, ROW_NOTE_N, _p("position from %d access points right now", s_est_used),
                     s_est_used);
        else
            snprintf(note, ROW_NOTE_N, _p("%u access points learned so far", s_wl_count),
                     (unsigned)s_wl_count);
        *chip = s_estimated ? COL_TRUST_ODD : s_wl_on ? COL_CHIP_SET : COL_BTN;
        break;
    case UI_SET_WIFI: {
        char ssid[33];
        const bool joined = wifi_sta_ssid(ssid, sizeof(ssid));
        snprintf(name, ROW_NAME_N, "%s", _("wifi network"));
        if (s_setup != SETUP_NONE) {
            snprintf(value, ROW_VALUE_N, "%s", _("setting up"));
            snprintf(note, ROW_NOTE_N, "%s", _("the box below says what to do"));
            *chip = COL_CHIP_SET;
        } else if (joined) {
            snprintf(value, ROW_VALUE_N, "%.32s", ssid);
            snprintf(note, ROW_NOTE_N, "%s", _("tap to join a different network"));
            *chip = COL_CHIP_NET;
        } else {
            snprintf(value, ROW_VALUE_N, "%s", _("offline"));
            snprintf(note, ROW_NOTE_N, "%s", _("tap to open the setup portal"));
            *chip = COL_BTN;
        }
        break;
    }
    case UI_SET_ABOUT: {
        const esp_app_desc_t *d = esp_app_get_description();
        snprintf(name, ROW_NAME_N, "%s", _("licences"));
        snprintf(value, ROW_VALUE_N, "%s", _("show"));
        snprintf(note, ROW_NOTE_N, _("%.31s - libraries and the world map"), d ? d->version : "?");
        *chip = COL_BTN;
        break;
    }
    default:
        name[0] = value[0] = note[0] = '\0';
        *chip = COL_BTN;
        break;
    }
}

/* 0062: a panel's heading, and where the line beside it may start: 150
 * in, as the English always had it, or past a longer translation. */
static int heading(const ui_rect_t *p, const char *s)
{
    gfx_draw_text(p->x + 18, p->y + 18, s, TEXT_SCALE, p->w - 36, COL_STATUS_FG);
    const int end = p->x + 18 + gfx_text_w(s, TEXT_SCALE) + 24;
    return end > p->x + 150 ? end : p->x + 150;
}

static void draw_panel(void)
{
    if (!s_panel) return;
    ui_rect_t p;
    ui_panel_rect(gfx_w(), gfx_h(), &p);
    box(p.x, p.y, p.w, p.h, COL_PANEL_BG, COL_BTN_EDGE);
    /* 0062: the hint after the heading, at 150 as before unless a
     * translated heading is longer than the English. */
    const int hx = heading(&p, _("settings"));
    gfx_draw_text(hx, p.y + 20, _("tap a row to change it"), TEXT_SCALE, p.x + p.w - 20 - hx, COL_DIM);
    /* Statics: three strings a row are past CLAUDE.md's few hundred. */
    static char n[ROW_NAME_N], v[ROW_VALUE_N], t[ROW_NOTE_N];
    for (int i = 0; i < UI_SET_COUNT; i++) {
        const int ry = p.y + UI_SP_HEAD_H + i * UI_SP_ROW_H;
        uint16_t chip;
        row_text(i, n, v, t, &chip);
        gfx_fill_rect(p.x + 14, ry, p.w - 28, UI_SP_ROW_H - 8, COL_ROW_BG);
        int cw = gfx_text_w(v, TEXT_SCALE) + 28;
        if (cw < 90) cw = 90;
        const int cx = p.x + p.w - 24 - cw;
        gfx_draw_text(p.x + 30, ry + 6, n, TEXT_SCALE, cx - p.x - 40, COL_STATUS_FG);
        gfx_draw_text(p.x + 30, ry + 30, t, TEXT_SCALE, cx - p.x - 40, COL_NOTE);
        gfx_fill_rect(cx, ry + 8, cw, UI_SP_ROW_H - 24, chip);
        text_centred(cx + cw / 2, ry + 8 + (UI_SP_ROW_H - 24) / 2, v, cw - 8, COL_STATUS_FG);
    }
    box(p.x + 14, p.y + p.h - 56, 150, 44, COL_BTN, COL_BTN_EDGE);
    text_centred(p.x + 89, p.y + p.h - 34, _("close"), 140, COL_STATUS_FG);
    /* 0047: the way back, where a launcher is above */
    if (feckless_launcher_present()) {
        const int ew = UI_SP_EXIT_W - 24, ex = p.x + p.w - 14 - ew;
        box(ex, p.y + p.h - 56, ew, 44, COL_BTN, COL_BTN_EDGE);
        text_centred(ex + ew / 2, p.y + p.h - 34, _("to launcher"), ew - 10, COL_STATUS_FG);
    }
}

/* src: original drawPinPanel()'s and draw_pins()' colours. */
#define COL_SAVE        RGB(40, 110, 60)
#define COL_ROW_TARGET  RGB(110, 45, 25)
#define COL_DEL         RGB(235, 120, 120)
#define COL_PIN         RGB(200, 40, 140)
#define COL_PIN_TARGET  RGB(230, 80, 40)

static void draw_pins_panel(const gnss_fix_t *fix)
{
    if (!s_pins) return;
    ui_rect_t p;
    ui_pins_rect(gfx_w(), gfx_h(), &p);
    const int rows = ui_pins_rows(gfx_w(), gfx_h());
    const bool can_save = gnss_coarse(fix) && s_wp.n < WP_MAX;
    const int target = wp_target(&s_wp);
    box(p.x, p.y, p.w, p.h, COL_PANEL_BG, COL_BTN_EDGE);
    gfx_draw_text(p.x + 18, p.y + 18, _("saved points"), TEXT_SCALE, 300, COL_STATUS_FG);
    gfx_fill_rect(p.x + p.w - 200, p.y + 12, 186, 44, can_save ? COL_SAVE : COL_BTN);
    text_centred(p.x + p.w - 107, p.y + 34,
                 !gnss_coarse(fix) ? _("no fix") : s_wp.n >= WP_MAX ? _("list full") : _("save here"),
                 180, can_save ? COL_STATUS_FG : COL_NOTE);

    static char line[128];
    for (int r = 0; r < rows; r++) {
        const int i = s_pins_scroll + r;
        if (i >= s_wp.n) break;
        const wp_point_t *w = &s_wp.p[i];
        const int ry = p.y + UI_PP_HEAD_H + r * UI_PP_ROW_H;
        gfx_fill_rect(p.x + 14, ry, p.w - 28, UI_PP_ROW_H - 8, i == target ? COL_ROW_TARGET : COL_ROW_BG);
        if (gnss_coarse(fix)) {
            const double m = wp_distance_m(fix->lat, fix->lon, w->lat, w->lon);
            const int b = (int)wp_bearing_deg(fix->lat, fix->lon, w->lat, w->lon);
            if (m < 1000.0) snprintf(line, sizeof(line), _("%s   %d m   %03d deg"), w->name, (int)m, b);
            else snprintf(line, sizeof(line), _("%s   %.1f km   %03d deg"), w->name, m / 1000.0, b);
        } else {
            snprintf(line, sizeof(line), "%s   %.5f %.5f", w->name, w->lat, w->lon);
        }
        const int cy = ry + (UI_PP_ROW_H - 8) / 2;
        gfx_draw_text(p.x + 30, cy - GFX_GLYPH_H(TEXT_SCALE) / 2, line, TEXT_SCALE, p.w - 150, COL_STATUS_FG);
        text_centred(p.x + p.w - 50, cy, _("del"), 60, COL_DEL);
    }
    if (s_wp.n == 0)
        text_centred(p.x + p.w / 2, p.y + p.h / 2, _("none yet - save here drops one"), p.w - 40, COL_NOTE);

    box(p.x + 14, p.y + p.h - 56, 150, 44, COL_BTN, COL_BTN_EDGE);
    text_centred(p.x + 89, p.y + p.h - 34, _("close"), 140, COL_STATUS_FG);
    if (target >= 0) {
        box(p.x + 178, p.y + p.h - 56, 210, 44, COL_ROW_TARGET, COL_BTN_EDGE);
        text_centred(p.x + 283, p.y + p.h - 34, _("stop guiding"), 200, COL_STATUS_FG);
    }
    if (s_wp.n > rows) {
        box(p.x + p.w - 154, p.y + p.h - 56, 64, 44, COL_BTN, COL_BTN_EDGE);
        text_centred(p.x + p.w - 122, p.y + p.h - 34, _("up"), 60, COL_STATUS_FG);
        box(p.x + p.w - 80, p.y + p.h - 56, 64, 44, COL_BTN, COL_BTN_EDGE);
        text_centred(p.x + p.w - 48, p.y + p.h - 34, _("down"), 60, COL_STATUS_FG);
    }
}

/* ---- the licences page (0037) ---- */

/* src: SETUP_LINE, TEXT_SCALE's glyphs and a 10 px gap. */
#define ABOUT_LINE      SETUP_LINE

/*
 * What this firmware is made of, as libversions.h has it: the module,
 * the checkout it was built from, and its licence, in three columns. The
 * columns are as wide as their longest entry, measured once; a line that
 * still does not fit is cut at the panel's edge by gfx_draw_text().
 * Paged with up and down, as the saved points are.
 */
static void draw_about(void)
{
    if (!s_about) return;
    ui_rect_t p;
    ui_about_rect(gfx_w(), gfx_h(), &p);
    const int rows = ui_about_rows(gfx_w(), gfx_h(), ABOUT_LINE);
    static int cw[3];
    if (!cw[0]) {
        for (int i = 0; i < LIBVERSIONS_COUNT; i++)
            for (int c = 0; c < 3; c++) {
                const int w = gfx_text_w(k_libversions[i][c], TEXT_SCALE);
                if (w > cw[c]) cw[c] = w;
            }
    }
    /* src: draw_panel()'s 30 px text inset and its 24 px right margin. */
    const int left = p.x + 30, right = p.x + p.w - 24, gap = 24;
    int x2 = right - cw[2], x1 = x2 - gap - cw[1];
    if (x1 < left + 200) {          /* a long name keeps at least 200 px */
        x1 = left + 200;
        x2 = x1 + cw[1] + gap;
    }

    box(p.x, p.y, p.w, p.h, COL_PANEL_BG, COL_BTN_EDGE);
    const int hx = heading(&p, _("licences"));
    gfx_draw_text(hx, p.y + 20, "github.com/Sudrien/errant-moving-map",
                  TEXT_SCALE, p.x + p.w - 20 - hx, COL_DIM);
    for (int r = 0; r < rows; r++) {
        const int i = s_about_scroll + r;
        if (i >= LIBVERSIONS_COUNT) break;
        const int y = p.y + UI_SP_HEAD_H + r * ABOUT_LINE;
        gfx_draw_text(left, y, k_libversions[i][0], TEXT_SCALE, x1 - gap - left, COL_STATUS_FG);
        gfx_draw_text(x1, y, k_libversions[i][1], TEXT_SCALE, x2 - gap - x1, COL_NOTE);
        gfx_draw_text(x2, y, k_libversions[i][2], TEXT_SCALE, right - x2, COL_NOTE);
    }

    box(p.x + 14, p.y + p.h - 56, 150, 44, COL_BTN, COL_BTN_EDGE);
    text_centred(p.x + 89, p.y + p.h - 34, _("close"), 140, COL_STATUS_FG);
    if (LIBVERSIONS_COUNT > rows) {
        /* three ints and the words: 36 at the most in English, as
         * -Wformat-truncation counts, and room for a translation */
        static char page[64];
        snprintf(page, sizeof(page), _("%d-%d of %d"), s_about_scroll + 1,
                 s_about_scroll + rows < LIBVERSIONS_COUNT ? s_about_scroll + rows : LIBVERSIONS_COUNT,
                 LIBVERSIONS_COUNT);
        text_centred(p.x + p.w / 2, p.y + p.h - 34, page, 240, COL_DIM);
        box(p.x + p.w - 154, p.y + p.h - 56, 64, 44, COL_BTN, COL_BTN_EDGE);
        text_centred(p.x + p.w - 122, p.y + p.h - 34, _("up"), 60, COL_STATUS_FG);
        box(p.x + p.w - 80, p.y + p.h - 56, 64, 44, COL_BTN, COL_BTN_EDGE);
        text_centred(p.x + p.w - 48, p.y + p.h - 34, _("down"), 60, COL_STATUS_FG);
    }
}

/* A tap on the licences page: close, or a page up or down. */
static void about_tap(int x, int y)
{
    const int rows = ui_about_rows(gfx_w(), gfx_h(), ABOUT_LINE);
    switch (ui_about_at(x, y, gfx_w(), gfx_h())) {
    case UI_ABOUT_OUTSIDE:
    case UI_ABOUT_CLOSE:
        s_about = false;
        break;
    case UI_ABOUT_UP:
        s_about_scroll -= rows;
        if (s_about_scroll < 0) s_about_scroll = 0;
        break;
    case UI_ABOUT_DOWN:
        if (s_about_scroll + rows < LIBVERSIONS_COUNT) s_about_scroll += rows;
        break;
    default:
        break;
    }
}

/* ---- labels (0029) ---- */

/* What the last compose laid out, drawn after the lock is let go. In
 * BSS: forty of them are past CLAUDE.md's few hundred bytes of stack. */
static maplabel_placed_t s_placed[MAPLABEL_ON_SCREEN];
static int               s_nplaced;

/* Under s_lock, after mapview_compose(): the READY tiles' names laid out
 * over the map band, as the original's draw_labels() did its layout. */
static void labels_layout(void)
{
    static maplabel_src_t src[GRID_COUNT];
    s_nplaced = 0;
    if (!s_labels) return;
    const int n = mapview_label_srcs(&s_view, gfx_w(), gfx_h(), src);
    s_nplaced = maplabel_layout(src, n, SUBTILE_PX, gfx_w(), STATUS_H, ui_map_bottom(gfx_h()),
                                ARK12_H, gfx_text_w, s_placed, MAPLABEL_ON_SCREEN);
}

/*
 * src: original/mapengine.cpp draw_poi_dot(), draw_one_label(),
 * label_ink(), label_halo(). The ink is the style table's own colour for
 * the point, so a label matches what the tile would have drawn; the halo
 * is near-white by day and near-black by night, the only pair that
 * separates from water, park and building fills alike, eight ways round
 * at 2 px so the diagonals of an A or a V are not left bare. A POI gets
 * a ringed dot under its name: the rasteriser does not draw one
 * (style.c, has_fill 0) so that turning labels off takes the dots too.
 * Under the saved points and the marker, as there.
 */
static void draw_labels(void)
{
    const uint16_t halo = s_dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
    for (int i = 0; i < s_nplaced; i++) {
        const maplabel_placed_t *p = &s_placed[i];
        const uint16_t ink = STYLES[p->style].fill;
        if (p->style == S_POI) {
            gfx_fill_circle(p->ax, p->ay, MAPLABEL_DOT_R, halo);
            gfx_fill_circle(p->ax, p->ay, MAPLABEL_DOT_R - 1, ink);
            gfx_fill_circle(p->ax, p->ay, 2, halo);
        }
        for (int dy = -2; dy <= 2; dy += 2)
            for (int dx = -2; dx <= 2; dx += 2)
                if (dx || dy) gfx_draw_text(p->tx + dx, p->ty + dy, p->text, p->scale, p->tw, halo);
        gfx_draw_text(p->tx, p->ty, p->text, p->scale, p->tw, ink);
    }
}

/* A thick line, as a quadrilateral: gfx has no line. */
static void thick_line(double x0, double y0, double x1, double y1, double half, uint16_t c)
{
    double dx = x1 - x0, dy = y1 - y0;
    const double len = sqrt(dx * dx + dy * dy);
    if (len < 0.5) return;
    const double px = -dy / len * half, py = dx / len * half;
    const int xy[8] = { (int)lround(x0 + px), (int)lround(y0 + py), (int)lround(x1 + px), (int)lround(y1 + py),
                        (int)lround(x1 - px), (int)lround(y1 - py), (int)lround(x0 - px), (int)lround(y0 - py) };
    gfx_fill_poly(xy, 4, c);
}

/* Where a world point is in the window, which is centred on the view. */
static void to_screen(double vx, double vy, double lat, double lon, double *sx, double *sy)
{
    const merc_pt_t p = merc_from_ll(lat, lon, VIEW_ZOOM);
    *sx = gfx_w() / 2 + (p.x - vx) * SUBTILE_PX;
    *sy = gfx_h() / 2 + (p.y - vy) * SUBTILE_PX;
}

/*
 * The points on the map, as the original's draw_pins(): a teardrop whose
 * tip is the position (a circle centred there would sit half a diameter
 * off), haloed in the palette's opposite so it separates from water,
 * park and building fills alike, and the name above it. The target is
 * orange and ringed. Under the marker: the position dot is the one
 * thing that must always be findable.
 */
static void draw_pins_on_map(double vx, double vy)
{
    const int top = STATUS_H, bot = ui_map_bottom(gfx_h());
    const uint16_t halo = s_dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
    const int target = wp_target(&s_wp);
    for (int i = 0; i < s_wp.n; i++) {
        double fx, fy;
        to_screen(vx, vy, s_wp.p[i].lat, s_wp.p[i].lon, &fx, &fy);
        const int sx = (int)lround(fx), sy = (int)lround(fy);
        /* The map band only: not under the status bar or the row. */
        if (sx < -60 || sx > gfx_w() + 60 || sy < top + 50 || sy > bot) continue;
        const uint16_t ink = i == target ? COL_PIN_TARGET : COL_PIN;
        gfx_fill_rect(sx - 1, sy - 16, 3, 17, halo);
        if (i == target) gfx_fill_circle(sx, sy - 22, 13, ink);
        gfx_fill_circle(sx, sy - 22, 10, halo);
        gfx_fill_circle(sx, sy - 22, 8, ink);
        gfx_fill_circle(sx, sy, 2, ink);
        const int tw = gfx_text_w(s_wp.p[i].name, TEXT_SCALE);
        const int ty = sy - 42 - GFX_GLYPH_H(TEXT_SCALE) / 2;
        for (int dy = -2; dy <= 2; dy += 2)
            for (int dx = -2; dx <= 2; dx += 2)
                if (dx || dy)
                    gfx_draw_text(sx - tw / 2 + dx, ty + dy, s_wp.p[i].name, TEXT_SCALE, tw + 4, halo);
        gfx_draw_text(sx - tw / 2, ty, s_wp.p[i].name, TEXT_SCALE, tw + 4, ink);
    }
}

/*
 * A fixed-length arrow from the marker toward the target, as the
 * original's draw_target_guide(): GUIDE_R long, haloed, starting clear of
 * the marker's ring. Nothing when standing on it -- a bearing from a metre
 * of receiver noise spins, and a spinning arrow reads as a fault.
 */
static void draw_guide(double vx, double vy, int mx, int my)
{
    const int t = wp_target(&s_wp);
    if (t < 0) return;
    double tx, ty;
    to_screen(vx, vy, s_wp.p[t].lat, s_wp.p[t].lon, &tx, &ty);
    double dx = tx - mx, dy = ty - my;
    const double len = sqrt(dx * dx + dy * dy);
    if (len < 12.0) return;
    dx /= len;
    dy /= len;
    const uint16_t halo = s_dark ? RGB(0, 0, 0) : RGB(255, 255, 255);
    const double x0 = mx + dx * 16, y0 = my + dy * 16;
    const double x1 = mx + dx * (GUIDE_R - 16), y1 = my + dy * (GUIDE_R - 16);
    const double hx = mx + dx * GUIDE_R, hy = my + dy * GUIDE_R;
    const double px = -dy, py = dx;
    const int head_halo[6] = { (int)lround(hx + dx * 3), (int)lround(hy + dy * 3),
                               (int)lround(x1 + px * 13), (int)lround(y1 + py * 13),
                               (int)lround(x1 - px * 13), (int)lround(y1 - py * 13) };
    const int head[6] = { (int)lround(hx), (int)lround(hy),
                          (int)lround(x1 + px * 10), (int)lround(y1 + py * 10),
                          (int)lround(x1 - px * 10), (int)lround(y1 - py * 10) };
    thick_line(x0, y0, x1, y1, 3.0, halo);
    gfx_fill_poly(head_halo, 3, halo);
    thick_line(x0, y0, x1, y1, 1.5, COL_PIN_TARGET);
    gfx_fill_poly(head, 3, COL_PIN_TARGET);
}

/* ---- the fonts prompt (0063) ---- */

/* src: chosen, the setup box's edge and ground, and the settings panel's
 * 150 x 44 buttons; centred over the map. */
#define FONTS_W         (720)
#define FONTS_H         (SETUP_PAD * 3 + SETUP_LINE * 3 + 44)
#define FONTS_BTN_W     (200)

static void fonts_rect(int *x, int *y, int *w, int *h)
{
    *w = FONTS_W;
    *h = FONTS_H;
    *x = (gfx_w() - FONTS_W) / 2;
    *y = STATUS_H + (ui_map_bottom(gfx_h()) - STATUS_H - FONTS_H) / 2;
}

/* The two buttons along its foot: not now at the left, download at the
 * right, as Defeatist's prompt has them. */
static void fonts_button(int right, int *bx, int *by)
{
    int x, y, w, h;
    fonts_rect(&x, &y, &w, &h);
    *bx = right ? x + w - SETUP_PAD - FONTS_BTN_W : x + SETUP_PAD;
    *by = y + h - SETUP_PAD - 44;
}

/*
 * In the screen's language (0064). Defeatist keeps its prompt English,
 * for fear the language's own glyphs are among what is missing; here the
 * .bin builds in every character of every translation, this prompt's
 * among them (tools/gen_uifont.py reads the YAML), so what is missing is
 * a place name's. Under another launcher, that launcher's fonts draw it,
 * as they draw the rest of the screen.
 */
static void draw_fonts_prompt(void)
{
    if (!s_fonts_ask) return;
    int x, y, w, h;
    fonts_rect(&x, &y, &w, &h);
    gfx_fill_rect(x, y, w, h, COL_SETUP_EDGE);
    gfx_fill_rect(x + 2, y + 2, w - 4, h - 4, COL_SETUP_BG);
    char size[128];
    snprintf(size, sizeof(size), _("About %u KB, saved to the SD card."), fonts_missing_kb());
    const int tx = x + SETUP_PAD, tw = w - 2 * SETUP_PAD;
    gfx_draw_text(tx, y + SETUP_PAD, _("Download fonts?"), TEXT_SCALE, tw, COL_STATUS_FG);
    gfx_draw_text(tx, y + SETUP_PAD + SETUP_LINE, _("Some names on the map need fonts from the internet."),
                  TEXT_SCALE, tw, COL_STATUS_FG);
    gfx_draw_text(tx, y + SETUP_PAD + 2 * SETUP_LINE, size, TEXT_SCALE, tw, COL_NOTE);
    int bx, by;
    fonts_button(0, &bx, &by);
    box(bx, by, FONTS_BTN_W, 44, COL_BTN, COL_BTN_EDGE);
    text_centred(bx + FONTS_BTN_W / 2, by + 22, _("Not now"), FONTS_BTN_W - 10, COL_STATUS_FG);
    fonts_button(1, &bx, &by);
    box(bx, by, FONTS_BTN_W, 44, COL_BTN_LIT, COL_BTN_EDGE);
    text_centred(bx + FONTS_BTN_W / 2, by + 22, _("Download"), FONTS_BTN_W - 10, COL_STATUS_FG);
}

/* A tap while it is up: one of its buttons, or nothing -- it waits for
 * an answer rather than vanish under a pan. */
static void fonts_tap(int px, int py)
{
    for (int right = 0; right < 2; right++) {
        int bx, by;
        fonts_button(right, &bx, &by);
        if (px >= bx && px < bx + FONTS_BTN_W && py >= by && py < by + 44) {
            s_fonts_ask = false;
            if (right) {
                ESP_LOGI(TAG, "fonts: download asked for");
                fonts_download();
            } else {
                ESP_LOGI(TAG, "fonts: not now");
                fonts_not_now();
            }
            return;
        }
    }
}

/* Once a pass: the card's fonts looked after, a result put in the setup
 * box, and the prompt raised or dropped. Raised only over the bare map:
 * never over a panel or the setup box, which have their own taps. */
static void fonts_step(void)
{
    const char *msg;
    if (fonts_poll(&msg)) {
        setup_note(msg);
        s_dirty = true;
    }
    const bool clear = !s_panel && !s_pins && !s_about && s_setup == SETUP_NONE && !s_screen_off;
    const bool want = fonts_should_ask();
    if (!s_fonts_ask && want && clear) {
        s_fonts_ask = true;
        s_dirty = true;
        ESP_LOGI(TAG, "fonts: a character no font here has; asking");
    } else if (s_fonts_ask && !want) {
        s_fonts_ask = false;            /* the card went, or a download started */
        s_dirty = true;
    }
}

/* ---- Wi-Fi on the glass (u-errant-0015) ---- */

/*
 * The phone's setup form, typed on the screen: Avoidant's wifiui.c
 * add_form() and pick_network() (avoidant-launcher-for-m5tab5), as a
 * panel over the map rather than a loop that owns the screen -- here the
 * main loop draws and reads touch, and the portal's task joins. Opened
 * from the setup box while the portal waits; the portal's own checks,
 * join and save (portal_submit()), so the phone's form and this one
 * cannot disagree. Every buffer static (CLAUDE.md's stack rule).
 */
#define WF_NETS     24
#define WF_PAD      20
#define WF_SCALE    3
#define WF_TEXT_H   GFX_GLYPH_H(WF_SCALE)
#define WF_GAP      8
#define WF_OTHER    (-2)
#define COL_WF_BG    RGB(16, 18, 24)
#define COL_WF_FIELD RGB(26, 29, 38)
#define COL_WF_RULE  RGB(44, 48, 60)
#define COL_WF_GO    RGB(40, 130, 70)
#define COL_WF_BAD   RGB(220, 90, 80)
#define COL_WF_ON    RGB(120, 96, 40)
#define COL_WF_DIR   RGB(120, 190, 255)

/*
 * Where everything goes, from the screen's size. The keyboard's band is
 * placed first, from the foot up -- the bar (Cancel, space, Join), then
 * the four rows of keys -- and the fields get what is left above it, so
 * nothing is ever drawn under a key. Landscape (the map's usual way up)
 * puts each label beside its field to fit three rows in what remains;
 * portrait stacks them as Avoidant's page does.
 */
typedef struct {
    bool side;              /* labels beside the fields */
    int head_h;
    int box_h;
    int fx, fw;             /* a field's x and full width */
    int net_y, oth_y, pw_y, note_y;
    int lbl_dy;             /* a label's y from its row's (portrait: above it) */
    int kbd_y, key_h;
    int bar_y, bar_h;
    int cancel_w, join_w;   /* the bar: cancel | space | join */
    int row_h, cols;        /* the network list */
} wf_layout_t;

static void wf_layout(wf_layout_t *L)
{
    const int W = gfx_w(), H = gfx_h();
    L->side    = W > H;
    L->head_h  = L->side ? 60 : 110;
    L->box_h   = L->side ? 64 : 80;
    L->key_h   = L->side ? 68 : 80;
    L->bar_h   = L->side ? 68 : 80;
    L->bar_y   = H - WF_GAP - L->bar_h;
    L->kbd_y   = L->bar_y - WF_GAP - KBD_ROWS * L->key_h;
    L->cancel_w = L->side ? 240 : 180;
    L->join_w   = L->side ? 300 : 230;
    L->row_h   = L->side ? 62 : 84;
    L->cols    = L->side ? 2 : 1;
    if (L->side) {
        const int label_w = 300;
        L->fx = WF_PAD + label_w;
        L->fw = W - L->fx - WF_PAD;
        L->lbl_dy = (L->box_h - WF_TEXT_H) / 2;
        L->net_y = L->head_h + WF_GAP;
        L->oth_y = L->net_y + L->box_h + WF_GAP;
        L->pw_y  = L->oth_y + L->box_h + WF_GAP;
    } else {
        L->fx = WF_PAD;
        L->fw = W - 2 * WF_PAD;
        L->lbl_dy = -(WF_TEXT_H + 8);
        const int step = WF_TEXT_H + 8 + L->box_h + 14;
        L->net_y = L->head_h + WF_TEXT_H + 16;
        L->oth_y = L->net_y + step;
        L->pw_y  = L->oth_y + step;
    }
    L->note_y = L->pw_y + L->box_h + 6;
}

enum { WF_OFF, WF_PICK, WF_FORM };
enum { WF_F_OTHER, WF_F_PASS };

static int  s_wf;                                   /* WF_* */
static char s_wf_nets[WF_NETS][PORTAL_SSID_MAX + 1];
static int  s_wf_n, s_wf_pick = WF_OTHER, s_wf_page, s_wf_focus;
static char s_wf_other[PORTAL_SSID_MAX + 1];
static char s_wf_pass[65];
static bool s_wf_reveal;
static bool s_wf_from_form;                       /* the list was opened from the form */
static char s_wf_note[256];
static kbd_t s_wf_kb;

static bool wf_hit(int x, int y, int bx, int by, int bw, int bh)
{
    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

static void wf_text(int x, int y, const char *s, int max_w, uint16_t col)
{
    gfx_draw_text(x, y, s, WF_SCALE, max_w, col);
}

static void wf_button(int x, int y, int w, int h, const char *label, uint16_t bg)
{
    gfx_fill_rect(x, y, w, h, bg);
    int tw = gfx_text_w(label, WF_SCALE);
    if (tw > w - 16) tw = w - 16;
    wf_text(x + (w - tw) / 2, y + (h - WF_TEXT_H) / 2, label, w - 16, COL_STATUS_FG);
}

static void wf_header(const wf_layout_t *L, const char *title)
{
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), COL_WF_BG);
    gfx_fill_rect(0, 0, gfx_w(), L->head_h - WF_GAP, COL_SETUP_BG);
    wf_text(WF_PAD, (L->head_h - WF_GAP - WF_TEXT_H) / 2, title, gfx_w() - 2 * WF_PAD, COL_STATUS_FG);
}

/* The bar's three parts: 0 cancel, 1 space, 2 join; -1 off it. */
static void wf_bar_rect(const wf_layout_t *L, int part, int *x, int *w)
{
    const int W = gfx_w();
    if (part == 0) { *x = WF_PAD; *w = L->cancel_w; }
    else if (part == 2) { *x = W - WF_PAD - L->join_w; *w = L->join_w; }
    else { *x = WF_PAD + L->cancel_w + WF_GAP; *w = W - 2 * WF_PAD - L->cancel_w - L->join_w - 2 * WF_GAP; }
}

static int wf_bar_hit(const wf_layout_t *L, int x, int y)
{
    if (y < L->bar_y || y >= L->bar_y + L->bar_h) return -1;
    for (int p = 0; p < 3; p++) {
        int bx, bw;
        wf_bar_rect(L, p, &bx, &bw);
        if (x >= bx && x < bx + bw) return p;
    }
    return -1;
}

static void wf_close(void)
{
    s_wf = WF_OFF;
    memset(s_wf_pass, 0, sizeof(s_wf_pass));
}

/* From the setup box: the scan's list first, as the page opens on its
 * <select>. A failed try comes back with the name kept. */
static void wf_open(void)
{
    wf_layout_t L;
    wf_layout(&L);
    s_wf_n = portal_networks(s_wf_nets, WF_NETS);
    s_wf_page = 0;
    s_wf_reveal = false;
    s_wf_note[0] = '\0';
    memset(s_wf_pass, 0, sizeof(s_wf_pass));
    s_wf_kb = (kbd_t){ .x = 0, .y = L.kbd_y, .w = gfx_w(), .key_h = L.key_h, .scale = WF_SCALE,
                       .key = COL_BTN, .text = COL_STATUS_FG, .on = COL_WF_ON };
    s_wf = WF_PICK;
    s_wf_from_form = false;
    portal_keepalive();
    ESP_LOGI(TAG, "setup: the form on the screen, %d networks heard", s_wf_n);
}

/* The list: rows in columns between the header and the bar. */
static int wf_rows(const wf_layout_t *L) { return (L->bar_y - WF_GAP - L->head_h) / L->row_h; }
static int wf_per_page(const wf_layout_t *L) { return wf_rows(L) * L->cols; }

static void draw_wf_pick(void)
{
    wf_layout_t L;
    wf_layout(&L);
    const int rows = wf_rows(&L), per = wf_per_page(&L), n = s_wf_n + 1;   /* first: other or hidden */
    const int pages = (n + per - 1) / per;
    if (s_wf_page >= pages) s_wf_page = pages - 1;
    const int col_w = (gfx_w() - WF_PAD) / L.cols;
    wf_header(&L, _("Choose a network"));
    for (int k = 0; k < per; k++) {
        const int i = s_wf_page * per + k - 1;
        if (i >= s_wf_n) break;
        const int x = WF_PAD + (k / rows) * col_w, y = L.head_h + (k % rows) * L.row_h;
        wf_text(x, y + (L.row_h - WF_TEXT_H) / 2, i < 0 ? _("Other or hidden network") : s_wf_nets[i],
                col_w - WF_PAD, i < 0 ? COL_WF_DIR : COL_STATUS_FG);
        gfx_fill_rect(x, y + L.row_h - 2, col_w - WF_PAD, 2, COL_WF_RULE);
    }
    const int bw = (gfx_w() - 4 * WF_PAD) / 3;
    const char *labels[3] = { _("Back"), _("Prev"), _("Next") };
    const bool on[3] = { true, s_wf_page > 0, s_wf_page < pages - 1 };
    for (int b = 0; b < 3; b++)
        wf_button(WF_PAD + b * (bw + WF_PAD), L.bar_y, bw, L.bar_h, labels[b], on[b] ? COL_BTN : COL_WF_RULE);
}

static void wf_pick_tap(int x, int y)
{
    wf_layout_t L;
    wf_layout(&L);
    const int rows = wf_rows(&L), per = wf_per_page(&L);
    if (y >= L.bar_y) {
        const int bw = (gfx_w() - 4 * WF_PAD) / 3;
        const int b = (x - WF_PAD) / (bw + WF_PAD);
        const int pages = (s_wf_n + 1 + per - 1) / per;
        if (b == 0) {           /* back to the form, or out if it was never open */
            if (s_wf_from_form) s_wf = WF_FORM;
            else wf_close();
        }
        else if (b == 1 && s_wf_page > 0) s_wf_page--;
        else if (b == 2 && s_wf_page < pages - 1) s_wf_page++;
        return;
    }
    if (y < L.head_h || y >= L.head_h + rows * L.row_h || x < WF_PAD) return;
    const int col_w = (gfx_w() - WF_PAD) / L.cols;
    const int col = (x - WF_PAD) / col_w;
    if (col >= L.cols) return;
    const int i = s_wf_page * per + col * rows + (y - L.head_h) / L.row_h - 1;
    if (i >= s_wf_n) return;
    s_wf_pick = i < 0 ? WF_OTHER : i;
    s_wf_focus = i < 0 ? WF_F_OTHER : WF_F_PASS;
    s_wf_note[0] = '\0';
    s_wf = WF_FORM;
}

/* A text field; the focused one has a caret and a lit edge. */
static void wf_field(const wf_layout_t *L, int y, int w, const char *s, bool masked, bool focus,
                     const char *placeholder)
{
    static char shown[68];
    gfx_fill_rect(L->fx, y, w, L->box_h, focus ? COL_WF_GO : COL_WF_RULE);
    gfx_fill_rect(L->fx + 3, y + 3, w - 6, L->box_h - 6, COL_WF_FIELD);
    const size_t n = strlen(s);
    if (masked) { memset(shown, '*', n); shown[n] = '\0'; }
    else snprintf(shown, sizeof(shown), "%s", s);
    if (focus) strcat(shown, "_");
    const int ty = y + (L->box_h - WF_TEXT_H) / 2;
    if (!n && !focus && placeholder) wf_text(L->fx + 16, ty, placeholder, w - 32, COL_NOTE);
    else gfx_draw_text_tail(L->fx + 16, ty, shown, WF_SCALE, w - 32, COL_STATUS_FG);
}

static int wf_show_w(const wf_layout_t *L) { return L->side ? 140 : 150; }

static void draw_wf_form(void)
{
    wf_layout_t L;
    wf_layout(&L);
    const bool typed = s_wf_pick == WF_OTHER;
    if (!typed && s_wf_focus == WF_F_OTHER) s_wf_focus = WF_F_PASS;
    const int lx = WF_PAD, lw = L.side ? L.fx - 2 * WF_PAD : gfx_w() - 2 * WF_PAD;
    wf_header(&L, _("Add a network"));

    wf_text(lx, L.net_y + L.lbl_dy, _("Network"), lw, COL_STATUS_FG);
    gfx_fill_rect(L.fx, L.net_y, L.fw, L.box_h, COL_BTN);
    wf_text(L.fx + 16, L.net_y + (L.box_h - WF_TEXT_H) / 2,
            typed ? _("Other or hidden network") : s_wf_nets[s_wf_pick], L.fw - 90, COL_STATUS_FG);
    {
        const int cx = L.fx + L.fw - 40, cy = L.net_y + L.box_h / 2;
        const int tri[6] = { cx - 16, cy - 8, cx + 16, cy - 8, cx, cy + 12 };
        gfx_fill_poly(tri, 3, COL_STATUS_FG);
    }
    if (typed) {
        wf_text(lx, L.oth_y + L.lbl_dy, _("Network name"), lw, COL_STATUS_FG);
        wf_field(&L, L.oth_y, L.fw, s_wf_other, false, s_wf_focus == WF_F_OTHER, _("as the router spells it"));
    }
    const int sw = wf_show_w(&L);
    wf_text(lx, L.pw_y + L.lbl_dy, _("Password"), lw, COL_STATUS_FG);
    wf_field(&L, L.pw_y, L.fw - sw - WF_GAP, s_wf_pass, !s_wf_reveal, s_wf_focus == WF_F_PASS, NULL);
    wf_button(L.fx + L.fw - sw, L.pw_y, sw, L.box_h, s_wf_reveal ? _("Hide") : _("Show"),
              s_wf_reveal ? COL_WF_ON : COL_BTN);
    if (s_wf_note[0]) {
        const int step = GFX_GLYPH_H(TEXT_SCALE) + 6;
        int rows = (L.kbd_y - WF_GAP - L.note_y) / step;
        if (rows > 3) rows = 3;
        if (rows > 0)
            gfx_draw_para(L.fx, L.note_y, s_wf_note, TEXT_SCALE, L.fw, step, rows, COL_WF_BAD);
    }

    kbd_draw(&s_wf_kb);
    const char *labels[3] = { _("Cancel"), _("space"), _("Join and save") };
    const uint16_t cols[3] = { COL_BTN, COL_BTN, COL_WF_GO };
    for (int p = 0; p < 3; p++) {
        int bx, bw;
        wf_bar_rect(&L, p, &bx, &bw);
        wf_button(bx, L.bar_y, bw, L.bar_h, labels[p], cols[p]);
    }
}

static void wf_form_tap(int x, int y)
{
    wf_layout_t L;
    wf_layout(&L);
    const bool typed = s_wf_pick == WF_OTHER;
    char *buf = s_wf_focus == WF_F_OTHER ? s_wf_other : s_wf_pass;
    const size_t cap = s_wf_focus == WF_F_OTHER ? sizeof(s_wf_other) : sizeof(s_wf_pass);
    const int sw = wf_show_w(&L);
    portal_keepalive();

    const int k = kbd_hit(&s_wf_kb, x, y);
    if (k != KBD_NONE) {
        /* an SSID is up to 32 bytes; a secret up to 64 */
        if (!(k > 0 && strlen(buf) + 1 >= cap)) kbd_edit(buf, cap, k);
        return;
    }
    if (wf_hit(x, y, L.fx, L.net_y, L.fw, L.box_h)) {
        s_wf_n = portal_networks(s_wf_nets, WF_NETS);
        if (s_wf_pick >= s_wf_n) s_wf_pick = WF_OTHER;
        s_wf = WF_PICK;
        s_wf_from_form = true;
        return;
    }
    if (typed && wf_hit(x, y, L.fx, L.oth_y, L.fw, L.box_h)) { s_wf_focus = WF_F_OTHER; return; }
    if (wf_hit(x, y, L.fx, L.pw_y, L.fw - sw - WF_GAP, L.box_h)) { s_wf_focus = WF_F_PASS; return; }
    if (wf_hit(x, y, L.fx + L.fw - sw, L.pw_y, sw, L.box_h)) { s_wf_reveal = !s_wf_reveal; return; }

    const int b = wf_bar_hit(&L, x, y);
    if (b == 0) { wf_close(); return; }
    if (b == 1) {
        if (strlen(buf) + 1 < cap) kbd_edit(buf, cap, ' ');
        return;
    }
    if (b != 2) return;

    const char *ssid = typed ? s_wf_other : s_wf_nets[s_wf_pick];
    switch (portal_submit(ssid, s_wf_pass)) {
    case PORTAL_SUBMIT_OK:
        wf_close();             /* the setup box says how the try goes */
        return;
    case PORTAL_SUBMIT_BUSY:
        snprintf(s_wf_note, sizeof(s_wf_note), "%s", _("Wi-Fi setup is busy; try again in a moment."));
        return;
    case PORTAL_SUBMIT_BAD_SSID:
        snprintf(s_wf_note, sizeof(s_wf_note), "%s", _("A network name is 1 to 32 characters."));
        s_wf_focus = WF_F_OTHER;
        return;
    case PORTAL_SUBMIT_NO_SECRET:
        snprintf(s_wf_note, sizeof(s_wf_note), "%s", _("Networks with no password are not kept."));
        return;
    default:
        snprintf(s_wf_note, sizeof(s_wf_note), _("A password is 8 to 63 characters, or a key of exactly "
                 "64 hex digits. This is %u."), (unsigned)strlen(s_wf_pass));
        return;
    }
}

static void draw_wifi_form(void)
{
    if (s_wf == WF_PICK) draw_wf_pick();
    else if (s_wf == WF_FORM) draw_wf_form();
}

/* Once a pass: the form goes with the portal. */
static void wf_step(void)
{
    if (s_wf != WF_OFF && s_setup != SETUP_ACTIVE) { wf_close(); s_dirty = true; }
}

/* The setup box's "type it here" button: while the portal waits. */
static bool setup_type_rect(int *x, int *y, int *w, int *h)
{
    if (s_setup != SETUP_ACTIVE) return false;
    portal_state_t ps;
    portal_state(&ps);
    if (ps.status != PORTAL_WAITING && ps.status != PORTAL_FAILED) return false;
    int bx, by, bw, bh;
    setup_box_rect(&bx, &by, &bw, &bh);
    *w = 340;
    *h = SETUP_LINE + 8;
    *x = bx + bw - SETUP_PAD - *w;
    *y = by + SETUP_PAD + 2 * SETUP_LINE - 8;
    return true;
}

/* ---- the receiver page and the maps page (u-errant-0018, 0019) ---- */

/*
 * The CardputerZero's receiver page and download page, on the Tab5: what
 * the receiver is saying -- the fix, the constellations, the counts, and
 * the last sentences as they came -- and, from it, "around here" fetched
 * onto the card. Full screen, as the Wi-Fi form; the same header and
 * bar.
 */
#define RX_LINE     (GFX_GLYPH_H(TEXT_SCALE) + 10)
#define RX_RAW_LINE (GFX_GLYPH_H(1) + 6)

static void rx_bar(const wf_layout_t *L, const char *a, uint16_t ca, const char *b, uint16_t cb)
{
    const int bw = (gfx_w() - 3 * WF_PAD) / 2;
    wf_button(WF_PAD, L->bar_y, bw, L->bar_h, a, ca);
    if (b) wf_button(2 * WF_PAD + bw, L->bar_y, bw, L->bar_h, b, cb);
}

static int rx_bar_hit(const wf_layout_t *L, int x, int y)
{
    const int bw = (gfx_w() - 3 * WF_PAD) / 2;
    if (y < L->bar_y || y >= L->bar_y + L->bar_h) return -1;
    if (x >= WF_PAD && x < WF_PAD + bw) return 0;
    if (x >= 2 * WF_PAD + bw && x < 2 * WF_PAD + 2 * bw) return 1;
    return -1;
}

static void draw_rx(const gnss_fix_t *fix)
{
    wf_layout_t L;
    wf_layout(&L);
    wf_header(&L, _("Receiver"));
    const int W = gfx_w();
    const int colw = L.side ? W / 2 - WF_PAD : W - 2 * WF_PAD;
    int y = L.head_h + WF_GAP;
    static char line[192];
#define RX(...) do { snprintf(line, sizeof(line), __VA_ARGS__); \
        gfx_draw_text(WF_PAD, y, line, TEXT_SCALE, colw, COL_STATUS_FG); y += RX_LINE; } while (0)
    RX(_("Data  %llu bytes, %llu sentences, %llu rejected"), (unsigned long long)gnss_bytes(),
       (unsigned long long)gnss_sentences(), (unsigned long long)gnss_rejected());
    if (s_sent_per_min >= 0) RX(_p("%d sentences a minute", s_sent_per_min), s_sent_per_min);
    RX(_("Fix  %s, %s  HDOP %.2f"), fix->status == 'A' ? _("valid") : _("none"),
       fix->mode == 3 ? "3D" : fix->mode == 2 ? "2D" : _("no fix"), fix->hdop);
    RX(_("Position  %.6f, %.6f  altitude %.0f m"), fix->lat, fix->lon, fix->altitude);
    RX(_("Speed  %.1f km/h  course %.0f"), fix->speed_kmh, fix->course);
    RX("UTC  %s  %s", fix->utc[0] ? fix->utc : "-", fix->date[0] ? fix->date : "");
    for (int i = 0; i < 4; i++)
        RX(_("%s %d in view, SNR %d-%d"), fix->cons[i].name ? fix->cons[i].name : "?",
           fix->cons[i].visible, fix->cons[i].worst_snr, fix->cons[i].best_snr);
    {
        const uint32_t c = gnss_first_coarse_ms(), f = gnss_first_fine_ms(), s0 = gnss_start_ms();
        char a[24] = "-", b[24] = "-";
        if (c) snprintf(a, sizeof(a), "%.1f s", (c - s0) / 1000.0);
        if (f) snprintf(b, sizeof(b), "%.1f s", (f - s0) / 1000.0);
        RX(_("First fix  %s, good fix %s"), a, b);
    }
    RX(_("PPS  %u pulses"), (unsigned)gnss_pps_count());
#undef RX

    /* the raw sentences: beside in landscape, below in portrait */
    static char raw[GNSS_RAW_LINES][GNSS_RAW_LEN];
    const int rx0 = L.side ? W / 2 + WF_PAD : WF_PAD;
    int ry = L.side ? L.head_h + WF_GAP : y + WF_GAP;
    const int rows = (L.bar_y - WF_GAP - ry - RX_LINE) / RX_RAW_LINE;
    gfx_draw_text(rx0, ry, _("Last sentences"), TEXT_SCALE, W - rx0 - WF_PAD, COL_NOTE);
    ry += RX_LINE;
    const int n = gnss_raw(raw, rows < GNSS_RAW_LINES ? rows : GNSS_RAW_LINES);
    for (int i = 0; i < n; i++)
        gfx_draw_text(rx0, ry + i * RX_RAW_LINE, raw[i], 1, W - rx0 - WF_PAD, COL_STATUS_FG);
    if (n == 0) gfx_draw_text(rx0, ry, _("nothing from the receiver yet"), TEXT_SCALE, W - rx0 - WF_PAD, COL_WAIT);

    rx_bar(&L, _("Back"), COL_BTN, _("Maps"), COL_WF_GO);
}

static void rx_tap(int x, int y)
{
    wf_layout_t L;
    wf_layout(&L);
    switch (rx_bar_hit(&L, x, y)) {
    case 0: s_rx = false; break;
    case 1: s_rx = false; s_maps = true; break;
    default: break;
    }
}

/* Where "around here" is: the fix, or the view's middle. */
static bool maps_place(const gnss_fix_t *fix, double *lat, double *lon)
{
    if (gnss_coarse(fix)) { *lat = fix->lat; *lon = fix->lon; return true; }
    if (!s_view.placed) return false;
    const double n = (double)(1u << VIEW_ZOOM);
    *lon = s_view.fx / n * 360.0 - 180.0;
    *lat = atan(sinh(M_PI * (1.0 - 2.0 * s_view.fy / n))) * 180.0 / M_PI;
    return true;
}

static void draw_maps(const gnss_fix_t *fix)
{
    wf_layout_t L;
    wf_layout(&L);
    wf_header(&L, _("Maps"));
    const int W = gfx_w(), tw = W - 2 * WF_PAD;
    int y = L.head_h + WF_GAP;
    static char line[192];
    dlrun_state_t st;
    dlrun_state(&st);
    netremote_stats_t ns;
    netremote_stats(&ns);
    double lat, lon;
    const bool place = maps_place(fix, &lat, &lon);
#define MP(c, ...) do { snprintf(line, sizeof(line), __VA_ARGS__); \
        gfx_draw_text(WF_PAD, y, line, TEXT_SCALE, tw, c); y += RX_LINE; } while (0)
    MP(COL_STATUS_FG, "%s", _("Around here: the four pieces nearest, some 220 km square, zoom 12 and 14"));
    if (place) MP(COL_NOTE, _("round %.4f, %.4f (%s)"), lat, lon, gnss_coarse(fix) ? _("the fix") : _("the middle of the map"));
    if (ns.date) {
        char d[16];
        snprintf(d, sizeof(d), "%04u-%02u-%02u", (unsigned)(ns.date / 10000),
                 (unsigned)(ns.date / 100 % 100), (unsigned)(ns.date % 100));
        MP(COL_NOTE, _("map data of %s, from source.coop"), d);
    }
    y += RX_LINE / 2;

    uint32_t xs[DLRUN_PIECES], ys[DLRUN_PIECES];
    const bool shown = st.phase != DLRUN_IDLE;
    if (shown) { memcpy(xs, st.xs, sizeof(xs)); memcpy(ys, st.ys, sizeof(ys)); }
    else if (place) dlpiece_around(lat, lon, xs, ys);
    if (shown || place) {
        for (int i = 0; i < DLRUN_PIECES; i++) {
            char what[64];
            if (!shown) snprintf(what, sizeof(what), "%s", "");
            else if (i < st.piece || (st.phase == DLRUN_DONE)) snprintf(what, sizeof(what), "%s", _("done"));
            else if (i == st.piece && st.phase == DLRUN_RUNNING)
                snprintf(what, sizeof(what), st.total ? _("%d%% of %.1f MB") : _("reading the directories"),
                         st.total ? (int)(st.done * 100 / st.total) : 0, st.total / 1048576.0);
            else snprintf(what, sizeof(what), "%s", i == st.piece ? _("stopped") : _("waiting"));
            MP(COL_STATUS_FG, "8/%u/%u   %s", (unsigned)xs[i], (unsigned)ys[i], what);
        }
    }
    y += RX_LINE / 2;
    switch (st.phase) {
    case DLRUN_RUNNING:
        MP(COL_WAIT, "%s", _("Downloading. The map goes on meanwhile; leaving this page does not stop it."));
        break;
    case DLRUN_DONE:
        MP(COL_WF_GO, _p("Done: %d pieces on the card", st.got), st.got);
        if (st.skipped) MP(COL_NOTE, _p("%d already there", st.skipped), st.skipped);
        break;
    case DLRUN_FAILED:
        MP(COL_WF_BAD, _("Stopped: %s. Download again to carry on."), st.msg);
        break;
    case DLRUN_CANCELLED:
        MP(COL_NOTE, "%s", _("Cancelled. Pieces finished are kept; download again to carry on."));
        break;
    default:
        /* u-errant-0022: the network itself, not whether the build is
         * open -- s_online is the latter, and said "needs a network" on
         * Wi-Fi while the build waited for a date */
        if (!net_online()) MP(COL_WAIT, "%s", _("Needs a network: settings, wifi network."));
        else if (!ns.build[0] || !ns.open) MP(COL_WAIT, "%s", _("Finding the newest map data..."));
        else if (!place) MP(COL_WAIT, "%s", _("No fix and no place on the map yet."));
        break;
    }
#undef MP
    const bool can = net_online() && ns.open && ns.build[0] && ns.date && place && st.phase != DLRUN_RUNNING;
    if (st.phase == DLRUN_RUNNING) rx_bar(&L, _("Back"), COL_BTN, _("Cancel"), COL_WF_BAD);
    else rx_bar(&L, _("Back"), COL_BTN, _("Download"), can ? COL_WF_GO : COL_WF_RULE);
}

static void maps_tap(int x, int y, const gnss_fix_t *fix)
{
    wf_layout_t L;
    wf_layout(&L);
    const int b = rx_bar_hit(&L, x, y);
    if (b == 0) { s_maps = false; return; }
    if (b != 1) return;
    dlrun_state_t st;
    dlrun_state(&st);
    if (st.phase == DLRUN_RUNNING) {
        ESP_LOGI(TAG, "maps: cancel asked for");
        dlrun_cancel();
        return;
    }
    netremote_stats_t ns;
    netremote_stats(&ns);
    double lat, lon;
    if (!net_online() || !ns.open || !ns.build[0] || !ns.date || !maps_place(fix, &lat, &lon)) return;
    if (!storage_present(STORAGE_SD)) {
        ESP_LOGW(TAG, "maps: no card");
        return;
    }
    ESP_LOGI(TAG, "maps: around %.4f,%.4f from %s", lat, lon, ns.build);
    dlrun_start(lat, lon, ns.build, ns.date);
}

/* Once a pass: pieces the download finished, into the grid and drawn. */
static void maps_step(void)
{
    char name[48];
    while (dlrun_take_new(name, sizeof(name))) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        mapgrid_t *g = grid();
        const bool ok = g && mapgrid_add_name(g, (uint8_t)(STORAGE_SD | GRID_IN_MAPS), name, false);
        const int redo = ok ? mapview_redo(&s_view, true) : 0;
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "maps: %s %s; %d tiles to draw again", name, ok ? "added" : "not added", redo);
        s_dirty = true;
    }
}

static void draw(const gnss_fix_t *fix)
{
    if (s_screen_off) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* The world until the map has a picture of its own (0021). */
    if (s_world && mapview_has_picture(&s_view)) {
        heap_caps_free(s_world);
        s_world = NULL;
        ESP_LOGI(TAG, "world: the map has a picture; backdrop freed");
    }
    /* u-errant-0017: with no map to show -- none on the card, none from
     * the network yet -- the world stands in for it where the view is,
     * magnified, so the position moves it as it would the map. Before
     * the view is placed, the whole world as at boot. */
    const bool world_view = s_world && s_view.placed;
    if (world_view) {
        const double n = (double)(1u << VIEW_ZOOM);
        worldtile_compose_at(s_world, SUBTILE_PX, gfx_fb(), gfx_w(), gfx_h(), gfx_w(),
                             s_view.fx / n, s_view.fy / n, WORLD_MAG, COL_STATUS_BG);
        s_nplaced = 0;
    } else if (s_world) {
        worldtile_compose(s_world, SUBTILE_PX, gfx_fb(), gfx_w(), gfx_h(), gfx_w());
        s_nplaced = 0;
    } else {
        mapview_compose(&s_view, gfx_fb(), gfx_w(), gfx_h(), gfx_w());
        labels_layout();
    }
    const int pending = mapview_pending(&s_view);
    const double vx = s_view.fx, vy = s_view.fy;
    /* Where the device is, not where the view is: a pan does not move
     * you. Each rank keeps its name with nothing near (places.h). */
    if (gnss_coarse(fix) && s_mark_ok)
        places_pick(&s_places, s_pidx_ok[0] ? s_pidx[0] : NULL, s_pidx_ok[1] ? s_pidx[1] : NULL,
                    VIEW_ZOOM, s_mark_x, s_mark_y);
    xSemaphoreGive(s_lock);
    /* The marker is where the device is, which is the window's centre
     * unless a pan has moved the view; off the screen it is not drawn.
     * No marker without a fix -- a remembered or seeded position is a
     * claim, not a placeholder (original/mapengine.cpp). */
    /* Pixels a tile at VIEW_ZOOM spans: the map's, or the world's. */
    const double ppt = world_view ? (double)SUBTILE_PX * WORLD_MAG / (double)(1u << VIEW_ZOOM)
                                  : (double)SUBTILE_PX;
    if (!world_view) {
        draw_labels();
        draw_pins_on_map(vx, vy);
    }
    if (gnss_coarse(fix) && s_mark_ok) {
        const double ox = (s_mark_x - vx) * ppt, oy = (s_mark_y - vy) * ppt;
        if (fabs(ox) < gfx_w() && fabs(oy) < gfx_h()) {
            const int cx = gfx_w() / 2 + (int)lround(ox), cy = gfx_h() / 2 + (int)lround(oy);
            if (!world_view) draw_guide(vx, vy, cx, cy);
            /* src: original/mapengine.cpp draw_marker(): above 3 km/h, a
             * needle along the course, 26 px from the middle of a 9 px
             * dot -- 17 px past it, here past this dot's ring. Below that
             * a parked receiver's course is noise, or empty and 0. */
            if (fix->speed_kmh > 3.0) {
                const double a = fix->course * M_PI / 180.0;
                const double len = MARKER_R + 3 + 17;
                const double ex = cx + len * sin(a), ey = cy - len * cos(a);
                thick_line(cx, cy, ex, ey, 3.0, COL_RING);
                thick_line(cx, cy, ex, ey, 1.5, gnss_fine(fix) ? COL_FINE : COL_COARSE);
            }
            gfx_fill_circle(cx, cy, MARKER_R + 3, COL_RING);
            gfx_fill_circle(cx, cy, MARKER_R, gnss_fine(fix) ? COL_FINE : COL_COARSE);
        }
    }
    draw_status(fix, pending);
    draw_footer();
    draw_setup();
    draw_panel();
    draw_pins_panel(fix);
    draw_about();
    draw_fonts_prompt();     /* 0063 */
    {
        int tx, ty, tw, th;
        if (s_wf == WF_OFF && setup_type_rect(&tx, &ty, &tw, &th)) {
            box(tx, ty, tw, th, COL_BTN_LIT, COL_BTN_EDGE);
            text_centred(tx + tw / 2, ty + th / 2, _("Type it here"), tw - 10, COL_STATUS_FG);
        }
    }
    if (s_rx) draw_rx(fix);          /* u-errant-0018 */
    else if (s_maps) draw_maps(fix); /* u-errant-0019 */
    draw_wifi_form();        /* u-errant-0015: over everything */
    gfx_blit(0, gfx_h());
}

/* ---- the render task ---- */

static const char *from_name(tilesrc_from_t f)
{
    switch (f) {
    case TILESRC_CACHE: return "cache";
    case TILESRC_LOCAL: return "card";
    case TILESRC_NET:   return "network";
    default:            return "nowhere";
    }
}

/*
 * One tile of the area cache, when the screen wants nothing (0026). Only
 * with a network: offline it waits where it is rather than burn through
 * the square marking everything failed. False when there was nothing to
 * do.
 */
static bool area_step(void)
{
    if (!s_src.remote) return false;
    tile_id_t id;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool was = s_area.active;
    const bool any = was && area_next(&s_area, &id);
    const area_t a0 = s_area;
    xSemaphoreGive(s_lock);
    /* The walk only knows it is over when asked for one more tile, so the
     * summary is here, on the call that finds none (0027: it was on the
     * last tile's, which still saw the walk active, and never printed). */
    if (!any) {
        if (was)
            ESP_LOGI(TAG, "area: %d tiles done -- %d from the network, %d already cached, "
                          "%d on the card, %d empty, %d failed",
                     a0.done, a0.fetched, a0.cached, a0.offline, a0.empty, a0.failed);
        return false;
    }

    tilesrc_from_t from;
    const tile_state_t t = tilesrc_store(&s_src, &s_render, id, 0, &from);

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (t == TILE_READY) {
        if (from == TILESRC_NET) s_area.fetched++;
        else if (from == TILESRC_LOCAL) s_area.offline++;
        else s_area.cached++;
    } else if (t == TILE_NODATA) {
        s_area.empty++;
    } else {
        s_area.failed++;
    }
    const area_t a = s_area;
    xSemaphoreGive(s_lock);
    s_dirty = true;     /* the button's percentage */

    if (a.done % 25 == 0)
        ESP_LOGI(TAG, "area: %d of %d", a.done, a.total);
    return true;
}

/*
 * One place block, if one is wanted and not held: original/mapengine.cpp
 * ensure_place_blocks() and load_place_block(), on the render task when
 * it has no tile to draw. Nine tiles, each from the cache, the card or
 * the network, their places layer decoded into the spare index, which
 * is swapped in if any tile read. One that did not is tried again after
 * PLACES_RETRY_US. True if a block was read.
 */
static bool places_step(void)
{
    static const uint8_t ZOOM[2] = { PLACES_FINE_Z, PLACES_COARSE_Z };
    if (!s_pidx[0]) return false;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool at = s_place_at;
    const double wx = s_place_wx, wy = s_place_wy;
    xSemaphoreGive(s_lock);
    if (!at) return false;
    const int64_t now = esp_timer_get_time();
    for (int i = 0; i < 2; i++) {
        const tile_id_t c = places_centre(VIEW_ZOOM, wx, wy, ZOOM[i]);
        if (s_pidx_ok[i] && s_pidx_have[i].x == c.x && s_pidx_have[i].y == c.y) continue;
        if (now < s_pidx_retry[i]) continue;

        const int64_t t0 = esp_timer_get_time();
        places_index_t *idx = s_pidx_w[i];
        places_begin(idx, ZOOM[i]);
        tile_id_t block[9];
        const int n = places_block(c, block);
        int read = 0;
        for (int k = 0; k < n && !idx->full; k++) {
            uint32_t len;
            if (tilesrc_fetch(&s_src, &s_render, block[k], &len, NULL) != TILE_READY) continue;
            places_sink_t sink = { idx, block[k] };
            if (maprender_points(&s_render, len, "places", places_part, &sink) == TILE_READY) read++;
        }
        if (read) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_pidx_w[i] = s_pidx[i];
            s_pidx[i] = idx;
            s_pidx_have[i] = c;
            s_pidx_ok[i] = true;
            xSemaphoreGive(s_lock);
            s_dirty = true;
        } else {
            s_pidx_retry[i] = now + PLACES_RETRY_US;
        }
        ESP_LOGI(TAG, "places: z%u/%u/%u block, %d of %d tiles read, %u places%s, in %u ms",
                 c.z, (unsigned)c.x, (unsigned)c.y, read, n, (unsigned)idx->n,
                 idx->full ? " (index full)" : "",
                 (unsigned)((esp_timer_get_time() - t0) / 1000));
        return true;
    }
    return false;
}

static void render_task(void *arg)
{
    (void)arg;
    bool had_remote = false;
    int64_t last_redo = esp_timer_get_time();
    uint32_t tiles = 0;
    for (;;) {
        /* The palette, between tiles, so no tile is drawn half in each. */
        if (s_want_dark != s_dark) {
            s_dark = s_want_dark;
            style_init(SUBTILE_PX, s_dark ? 1 : 0);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            mapview_restyle(&s_view, style_background());
            xSemaphoreGive(s_lock);
            s_dirty = true;
            ESP_LOGI(TAG, "palette: %s", s_dark ? "night" : "day");
        }

        /* Outside the lock: this may be seconds of HTTP. */
        netremote_update(&s_src);
        const bool remote = s_src.remote != NULL;
        s_online = remote;

        render_job_t job;
        uint16_t *px = NULL;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const int64_t now = esp_timer_get_time();
        if (remote && !had_remote) {
            /* The network has arrived: everything the card did not have
             * is worth asking it for. */
            const int n = mapview_redo(&s_view, true);
            if (n) ESP_LOGI(TAG, "network up: %d tile%s to try again", n, n == 1 ? "" : "s");
            last_redo = now;
        } else if (now - last_redo >= REDO_ERRORS_US) {
            mapview_redo(&s_view, false);
            last_redo = now;
        }
        had_remote = remote;
        /* The overview first: until it lands the screen has nothing at
         * all, and once it has, every tile still to come shows soft
         * rather than blank. The original put the first one behind the
         * grid because its boot screen already had a picture; this has
         * none (0014). */
        tile_id_t cz_id;
        uint16_t *cz_px = NULL;
        const bool cz_took = mapview_coarse_take(&s_view, &cz_id, &cz_px);
        const bool took = !cz_took && mapview_take(&s_view, &job, &px);
        /* The names go with the pixels: this buffer's set, and only for
         * a grid tile -- the overview and the area cache want none. */
        s_render.labels = took ? mapview_labels_for(&s_view, px) : NULL;
        xSemaphoreGive(s_lock);

        if (cz_took) {
            const int64_t t0 = esp_timer_get_time();
            tilesrc_from_t from;
            maprender_resize(&s_render, COARSE_PX);
            const tile_state_t t = tilesrc_draw(&s_src, &s_render, cz_id, cz_px, 0, &from);
            maprender_resize(&s_render, SUBTILE_PX);
            xSemaphoreTake(s_lock, portMAX_DELAY);
            mapview_coarse_commit(&s_view, cz_id, t);
            xSemaphoreGive(s_lock);
            s_dirty = true;
            ESP_LOGI(TAG, "overview %u/%u/%u in %u ms from %s: %s",
                     cz_id.z, (unsigned)cz_id.x, (unsigned)cz_id.y,
                     (unsigned)((esp_timer_get_time() - t0) / 1000), from_name(from),
                     t == TILE_READY ? "drawn" : t == TILE_NODATA ? "no data" : "FAILED");
            continue;
        }

        if (!took) {
            if (!places_step() && !area_step()) vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        const int64_t t0 = esp_timer_get_time();
        tilesrc_from_t from;
        const tile_state_t t = tilesrc_draw(&s_src, &s_render, job.id, px, SUBTILE_SPLIT, &from);
        s_render.labels = NULL;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        mapview_commit(&s_view, &job, t);
        xSemaphoreGive(s_lock);
        s_dirty = true;

        /* Sizes only for a tile that drew: otherwise they are whatever
         * the scratch last held (0024: a "no data" tile was logged with
         * the world tile's sizes). */
        if (t == TILE_READY)
            ESP_LOGI(TAG, "tile %u/%u/%u in %u ms from %s: drawn (%u -> %u bytes)",
                     job.id.z, (unsigned)job.id.x, (unsigned)job.id.y,
                     (unsigned)((esp_timer_get_time() - t0) / 1000), from_name(from),
                     (unsigned)s_render.last_bytes, (unsigned)s_render.last_inflated);
        else
            ESP_LOGI(TAG, "tile %u/%u/%u in %u ms from %s: %s",
                     job.id.z, (unsigned)job.id.x, (unsigned)job.id.y,
                     (unsigned)((esp_timer_get_time() - t0) / 1000), from_name(from),
                     t == TILE_NODATA ? "no data" : "FAILED");
        if ((++tiles % 16) == 0)
            ESP_LOGI(TAG, "render task stack: %u bytes never used",
                     (unsigned)uxTaskGetStackHighWaterMark(NULL));
    }
}

/* ---- the network ---- */

/* The radio when there is somewhere to join, or while setup wants it
 * for the portal; the cable regardless. */
static bool setup_owns_radio(void)
{
    return s_setup == SETUP_WANT || s_setup == SETUP_ACTIVE;
}
static bool want_wifi(void) { return wifistore_count() > 0 || setup_owns_radio(); }
static bool want_ntp(void)  { return true; }
/* The network's background join stays out of the way from the moment
 * setup asks for the radio, not only once the AP is up: otherwise its
 * scan and joins race the portal's own scan. */
static bool hook_portal_running(void) { return setup_owns_radio() || portal_running(); }

static void net_start(void)
{
    /* 0046: the network is the launcher's -- standalone.c's when this is
     * the .bin -- brought up with feckless_net_start() (feckless-libs' 6005): the
     * saved networks, Defeatist's list, Ethernet's class and its
     * configuration selector, the radio's task. What is the map's is its
     * policy: whether the radio is wanted, NTP, the portal. The
     * launcher's USB hook is kept (usb_register_class NULL). */
    ESP_LOGI(TAG, "%d saved network%s (the launcher's list)", wifistore_count(),
             wifistore_count() == 1 ? "" : "s");
    static const feckless_net_hooks_t hooks = {
        .ntp_enabled        = want_ntp,
        .wifi_enabled       = want_wifi,
        .portal_running     = hook_portal_running,
        .portal_stop        = portal_stop,
    };
    feckless_net_set_hooks(&hooks);
    if (!feckless_net_started()) ESP_LOGW(TAG, "the launcher has not started the network");
}

/* ---- day and night ---- */

/*
 * The original's rule (original/README.md "Day and night"): the palette
 * by whether the sun is up where the receiver is, and the backlight in
 * three steps, dim at night, full by day, and between for half an hour
 * either side of a crossing. Asked once a second.
 *
 * The time is the fix's, or the clock once SNTP has set it. The place is
 * the fix's, or the last one: a fix that drops to 'V' under a bridge is
 * not news about the sun, and the original's palette flickered night /
 * day / night at walking pace until it stopped treating it as such.
 * Without either, nothing changes.
 */
/* The backlight: 0 with the screen off, else `pct`, set only when it
 * changes. s_backlight -1 makes the next call set it whatever it is. */
static void backlight(int pct)
{
    if (s_screen_off) pct = 0;
    if (pct == s_backlight) return;
    lcd_backlight_set(pct);
    s_backlight = pct;
}

/* The overrides over what the sun says (0016): a held palette, and a
 * fixed backlight at one of the three automatic levels -- the original's
 * brightnessWanted(), which reused them rather than adding a scale. A
 * fixed level overrides the palette's dimming too: forcing the night
 * palette and asking for a bright screen is a coherent thing to want. */
static void apply_light(bool sun_dark, int sun_pct)
{
    s_sun_dark = sun_dark;
    const bool dark = s_theme == UI_THEME_DAY ? false
                    : s_theme == UI_THEME_NIGHT ? true : sun_dark;
    if (dark != s_want_dark) s_want_dark = dark;
    const int pct = s_bright == UI_BRIGHT_LOW  ? BRIGHT_NIGHT_PCT
                  : s_bright == UI_BRIGHT_MED  ? BRIGHT_DUSK_PCT
                  : s_bright == UI_BRIGHT_HIGH ? BACKLIGHT_PCT
                  : s_theme == UI_THEME_NIGHT  ? BRIGHT_NIGHT_PCT
                  : s_theme == UI_THEME_DAY    ? BACKLIGHT_PCT
                  : sun_pct;
    /* Parked and untouched: a step down from whatever is in force, the
     * overrides included -- the original's applyIdleDim() on
     * brightnessWanted(). */
    backlight(s_idle_dim ? motion_dim_pct(pct) : pct);
}

/* Where the sun is asked about: the fix, or the last known position
 * until there is one (0021), so a boot in the dark starts dark. */
static bool   s_sun_have;
static double s_sun_lat, s_sun_lon;

static void daylight(const gnss_fix_t *fix)
{
    static bool have_sun;
    static bool sun_dark;
    static int sun_pct = BACKLIGHT_PCT;
    if (gnss_coarse(fix)) {
        s_sun_lat = fix->lat;
        s_sun_lon = fix->lon;
        s_sun_have = true;
    }
    const double lat = s_sun_lat, lon = s_sun_lon;
    /* Without a position or a time the sun's answer is the last one, or
     * day; the overrides still apply. */
    if (!s_sun_have) { apply_light(sun_dark, sun_pct); return; }

    int y, m, d;
    double now;
    if (!(fix->status == 'A' && sun_from_nmea(fix->date, fix->utc, &y, &m, &d, &now))) {
        if (!wifi_ntp_synced()) { apply_light(sun_dark, sun_pct); return; }
        const time_t t = time(NULL);
        struct tm tm;
        gmtime_r(&t, &tm);
        y = tm.tm_year + 1900;
        m = tm.tm_mon + 1;
        d = tm.tm_mday;
        now = tm.tm_hour * 60.0 + tm.tm_min + tm.tm_sec / 60.0;
    }

    sun_day_t sd;
    sun_day(lat, lon, y, m, d, &sd);
    const bool dark = !sun_up(&sd, now);
    if (!have_sun || dark != sun_dark) {
        if (sd.kind == SUN_CROSSES)
            ESP_LOGI(TAG, "sun: rise %02d:%02dZ set %02d:%02dZ at %.3f,%.3f; now %s",
                     (int)sd.rise_min / 60, (int)sd.rise_min % 60,
                     (int)sd.set_min / 60, (int)sd.set_min % 60, lat, lon,
                     dark ? "night" : "day");
        else
            ESP_LOGI(TAG, "sun: %s all day at %.3f,%.3f",
                     sd.kind == SUN_ALWAYS_UP ? "up" : "down", lat, lon);
        sun_dark = dark;
        have_sun = true;
    }

    const double near = sun_to_crossing(&sd, now);
    sun_pct = (near >= 0 && near < DUSK_HALF_MIN) ? BRIGHT_DUSK_PCT
            : dark ? BRIGHT_NIGHT_PCT : BACKLIGHT_PCT;
    apply_light(sun_dark, sun_pct);
}

/* ---- setup ---- */

/* Touch at boot, as the original's wantsSetup(): any touch within the
 * window asks for the portal even with networks saved. */
static bool setup_asked(void)
{
    if (!touch_present()) return false;
    draw_message(same("Errant Moving Map"), _("Touch the screen now to set up Wi-Fi."));
    const int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < SETUP_WINDOW_US) {
        int x, y;
        if (touch_get(&x, &y)) {
            touch_swallow();
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(SETUP_POLL_MS));
    }
    return false;
}

/* Ask for the radio for the portal. setup_begin() runs before boot's
 * first wifi_request_apply(), so from there this is that call's to
 * make; from setup_step() it makes its own. */
static void setup_want(bool apply)
{
    s_setup = SETUP_WANT;
    s_setup_since = esp_timer_get_time();
    if (apply) wifi_request_apply();
}

/* Which setup this boot needs. The original's rule: the portal when
 * nothing is saved or a touch asked for it. Before the portal, a
 * Launcher install is asked for its networks, so a password typed into
 * Launcher is not asked for twice. */
static void setup_begin(bool asked)
{
    if (asked) {
        ESP_LOGI(TAG, "setup: asked for by touch");
        setup_want(false);
    } else if (wifistore_count() > 0) {
        s_setup = SETUP_NONE;
    } else if (launcher_present() && launcher_import_request() == ESP_OK) {
        ESP_LOGI(TAG, "setup: nothing saved; asking M5Launcher");
        s_setup = SETUP_IMPORT;
    } else {
        ESP_LOGI(TAG, "setup: nothing saved; starting the portal");
        setup_want(false);
    }
}

/* One step, from the loop. */
static void setup_step(void)
{
    switch (s_setup) {
    case SETUP_IMPORT: {
        li_status_t li;
        launcher_import_status(&li);
        if (li.phase == LI_RUNNING) return;
        if (wifistore_count() > 0) {
            setup_note(li.msg);
            s_setup = SETUP_NONE;
            wifi_request_apply();       /* the radio, and a join */
        } else {
            ESP_LOGI(TAG, "setup: %s", li.msg);
            setup_want(true);
        }
        s_dirty = true;
        return;
    }
    case SETUP_WANT:
        if (wifi_up()) {
            if (portal_start() == ESP_OK) s_setup = SETUP_ACTIVE;
        } else if (esp_timer_get_time() - s_setup_since >= SETUP_RADIO_US) {
            setup_note(_("Wi-Fi setup: the radio did not come up"));
            s_setup = SETUP_NONE;
            wifi_request_apply();
        }
        return;
    case SETUP_ACTIVE:
        if (portal_running()) return;
        {
            portal_state_t ps;
            portal_state(&ps);
            char msg[SETUP_A_N];
            switch (ps.status) {
            case PORTAL_SAVED:
                snprintf(msg, sizeof(msg), _("Wi-Fi: saved %s"), ps.last_ssid);
                break;
            case PORTAL_TIMEDOUT:
                snprintf(msg, sizeof(msg), _p("Wi-Fi setup closed after %d minutes with nothing saved",
                                              PORTAL_TIMEOUT_S / 60),
                         PORTAL_TIMEOUT_S / 60);
                break;
            case PORTAL_ERROR:
                snprintf(msg, sizeof(msg), "%s", _("Wi-Fi setup stopped: the radio failed"));
                break;
            default:
                snprintf(msg, sizeof(msg), "%s", _("Wi-Fi setup closed"));
                break;
            }
            setup_note(msg);
        }
        s_setup = SETUP_NONE;
        /* Back to what the saved list says: off with nothing saved, and
         * the background join otherwise. */
        wifi_request_apply();
        s_dirty = true;
        return;
    default:
        return;
    }
}

/* ---- pan, screen off, touch (0016) ---- */

/* One step of a pan: a third of the map's width or height, the original's
 * MARKER_BAND, which is also how far its follow band let the marker go. */
static void pan_step(int dx, int dy)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_view.grid.initialised) {
        xSemaphoreGive(s_lock);
        ESP_LOGI(TAG, "pan: nothing to pan yet");
        return;
    }
    if (!s_panning) {
        s_anchor_x = s_view.fx;
        s_anchor_y = s_view.fy;
        s_panning = true;
    }
    const double vis_h = ui_map_bottom(gfx_h()) - STATUS_H;
    s_anchor_x += dx * (gfx_w() * MARKER_BAND) / SUBTILE_PX;
    s_anchor_y += dy * (vis_h * MARKER_BAND) / SUBTILE_PX;
    mapview_centre_tiles(&s_view, s_anchor_x, s_anchor_y);
    xSemaphoreGive(s_lock);
}

/* Back to following the device: at once, rather than at the next fix,
 * which at the idle rate can be seconds away (original map_pan_reset()).
 * Without a fix the view stays where it is and stops being a pan. */
static void pan_reset(void)
{
    if (!s_panning) return;
    s_panning = false;
    if (!s_mark_ok) return;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    mapview_centre_tiles(&s_view, s_mark_x, s_mark_y);
    xSemaphoreGive(s_lock);
}

/*
 * The original's screenOff(): the wake target drawn first, so where to
 * press is not a secret, then the backlight to 0. A pan is dropped:
 * waking to a map of somewhere the device is not, hours later, is the
 * one way a pan can mislead. GNSS and the render task carry on, so the
 * grid is drawn when the screen comes back; the original stopped
 * rasterising instead, which saves power this does not.
 */
static void screen_off(void)
{
    const int W = gfx_w(), H = gfx_h();
    gfx_fill_rect(0, 0, W, H, RGB(0, 0, 0));
    box(W / 3, H / 3, W / 3, H / 3, RGB(0, 0, 0), COL_DIM);
    text_centred(W / 2, H / 2, _("touch here to wake"), W / 3 - 20, COL_DIM);
    gfx_blit(0, H);
    /* src: original screenOff(): the target shown for 700 ms. */
    vTaskDelay(pdMS_TO_TICKS(700));
    pan_reset();
    s_panel = false;
    s_pins = false;
    s_about = false;
    s_screen_off = true;
    backlight(0);
    gfx_fill_rect(0, 0, W, H, RGB(0, 0, 0));
    gfx_blit(0, H);
    ESP_LOGI(TAG, "screen: off (GNSS and tiles continue)");
}

static void screen_on(void)
{
    s_screen_off = false;
    s_backlight = -1;       /* whatever the light now calls for */
    s_dirty = true;
    ESP_LOGI(TAG, "screen: on");
}

/* 0061: the language from NVS, at boot. Absent -- the first boot, or a
 * launcher that gave the box no NVS -- is English. */
static void lang_load(void)
{
    uint8_t v;
    if (nvsh_get_u8(ERRANT_NVS_NS, LANG_NVS_KEY, &v) != ESP_OK) return;
    i18n_set_lang((i18n_lang_t)v);      /* out of range -> English */
    ESP_LOGI(TAG, "language: %s, from NVS", i18n_lang_code(i18n_lang()));
}

/* And to it, only when it differs. */
static void lang_save(void)
{
    const uint8_t v = (uint8_t)i18n_lang();
    uint8_t cur;
    if (nvsh_get_u8(ERRANT_NVS_NS, LANG_NVS_KEY, &cur) == ESP_OK && cur == v) return;
    const esp_err_t e = nvsh_set_u8(ERRANT_NVS_NS, LANG_NVS_KEY, v);
    if (e != ESP_OK)
        ESP_LOGW(TAG, "language: not kept (%s); English at the next start", esp_err_to_name(e));
}

static void row_tap(int row)
{
    switch (row) {
    case UI_SET_LANG:
        /* 0061: round, as Defeatist's: English, 简体中文, 日本語, Español,
         * Português, Français, Italiano, English. */
        i18n_set_lang((i18n_lang_t)((i18n_lang() + 1) % I18N_LANG_COUNT));
        lang_save();
        ESP_LOGI(TAG, "language: %s", i18n_lang_code(i18n_lang()));
        break;
    case UI_SET_THEME:
        s_theme = ui_theme_next(s_theme);
        ESP_LOGI(TAG, "palette: %s", s_theme == UI_THEME_AUTO ? "auto"
                                   : s_theme == UI_THEME_DAY ? "day" : "night");
        break;
    case UI_SET_BRIGHT:
        s_bright = ui_bright_next(s_bright);
        ESP_LOGI(TAG, "brightness: %d", (int)s_bright);
        break;
    case UI_SET_LABELS:
        /* A repaint, not a render: the names are drawn over the tiles. */
        s_labels = !s_labels;
        ESP_LOGI(TAG, "labels: %s", s_labels ? "on" : "off");
        break;
    case UI_SET_WIFILOC:
        if (!s_wl_ready) break;
        s_wl_on = !s_wl_on;
        if (!s_wl_on) {
            /* Off writes what was learned, and drops the estimate: the
             * original's wifiloc_set_enabled(). */
            s_wl_flush = true;
            xSemaphoreTake(s_wl_lock, portMAX_DELAY);
            s_wl_est_ok = false;
            xSemaphoreGive(s_wl_lock);
        }
        ESP_LOGI(TAG, "wifiloc: %s", s_wl_on ? "on" : "off");
        break;
    case UI_SET_WIFI:
        /* The portal, as at boot; the panel closes so the box shows. */
        s_panel = false;
        if (s_setup == SETUP_NONE) {
            ESP_LOGI(TAG, "setup: asked for from settings");
            setup_want(true);
        }
        break;
    case UI_SET_ABOUT:
        /* The page in the panel's place, from its first line. */
        s_panel = false;
        s_about = true;
        s_about_scroll = 0;
        ESP_LOGI(TAG, "licences: %d entries", LIBVERSIONS_COUNT);
        break;
    default:
        break;
    }
}

/*
 * One tap, in the original's order: the wake zone alone while the screen
 * is off; the panel, which takes every tap while it is open and closes on
 * one outside it; the setup box; the pan squares; the buttons.
 * Edge-triggered, one press one tap, and the press is swallowed after
 * anything that changes what is under the finger (touch.h).
 */
/* A tap on the saved points panel, as the original's pinPanelTouch(). */
static void pins_tap(int x, int y, const gnss_fix_t *fix)
{
    int row;
    const int rows = ui_pins_rows(gfx_w(), gfx_h());
    switch (ui_pins_at(x, y, gfx_w(), gfx_h(), &row)) {
    case UI_PINS_OUTSIDE:
    case UI_PINS_CLOSE:
        s_pins = false;
        break;
    case UI_PINS_SAVE:
        /* src: original wp_add_fix(): no fix, no point -- saving 0,0
         * because the receiver had not locked is the one failure that
         * looks like success. */
        if (!gnss_coarse(fix)) break;
        if (wp_add(&s_wp, fix->lat, fix->lon, NULL, utc_now(fix)) >= 0) {
            ESP_LOGI(TAG, "saved points: added %s at %.5f,%.5f",
                     s_wp.p[s_wp.n - 1].name, fix->lat, fix->lon);
            wp_write();
        }
        break;
    case UI_PINS_STOP:
        if (wp_target(&s_wp) >= 0) {
            wp_set_target(&s_wp, -1);
            ESP_LOGI(TAG, "saved points: guidance off");
        }
        break;
    case UI_PINS_UP:
        if (s_pins_scroll > 0) s_pins_scroll--;
        break;
    case UI_PINS_DOWN:
        if (s_pins_scroll + rows < s_wp.n) s_pins_scroll++;
        break;
    case UI_PINS_PICK: {
        const int i = s_pins_scroll + row;
        if (i >= s_wp.n) break;
        /* Tapping the target again stops guiding: the row is its own
         * toggle. */
        wp_set_target(&s_wp, i == wp_target(&s_wp) ? -1 : i);
        ESP_LOGI(TAG, "saved points: %s%s", wp_target(&s_wp) >= 0 ? "guiding to " : "guidance off",
                 wp_target(&s_wp) >= 0 ? s_wp.p[i].name : "");
        s_pins = false;
        break;
    }
    case UI_PINS_DELETE: {
        const int i = s_pins_scroll + row;
        if (i >= s_wp.n) break;
        ESP_LOGI(TAG, "saved points: removed %s", s_wp.p[i].name);
        wp_remove(&s_wp, i);
        wp_write();
        /* The list got shorter under the page. */
        while (s_pins_scroll > 0 && s_pins_scroll + rows > s_wp.n) s_pins_scroll--;
        break;
    }
    default:
        break;
    }
}

static void ui_touch(const gnss_fix_t *fix)
{
    static bool was_down;
    int x, y;
    const bool down = touch_get(&x, &y);
    const bool tap = down && !was_down;
    was_down = down;
    if (!tap) return;
    const int W = gfx_w(), H = gfx_h();
    /* Any tap, the wake included: original handleTouch(). */
    s_touch_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (s_idle_dim) {
        s_idle_dim = false;
        s_dirty = true;
        ESP_LOGI(TAG, "bright: idle dim off (touched)");
    }

    if (s_screen_off) {
        if (ui_wake_zone(x, y, W, H)) { screen_on(); touch_swallow(); }
        return;
    }
    s_dirty = true;
    if (s_rx) { rx_tap(x, y); touch_swallow(); return; }           /* u-errant-0018 */
    if (s_maps) { maps_tap(x, y, fix); touch_swallow(); return; }  /* u-errant-0019 */
    if (s_wf != WF_OFF) {       /* u-errant-0015: the form takes every tap */
        if (s_wf == WF_PICK) wf_pick_tap(x, y);
        else wf_form_tap(x, y);
        touch_swallow();
        return;
    }
    {
        int tx, ty, tw, th;
        if (setup_type_rect(&tx, &ty, &tw, &th) && x >= tx && x < tx + tw && y >= ty && y < ty + th) {
            wf_open();
            touch_swallow();
            return;
        }
    }
    if (s_fonts_ask) {          /* 0063: it takes every tap until answered */
        fonts_tap(x, y);
        touch_swallow();
        return;
    }
    if (s_pins) {
        pins_tap(x, y, fix);
        touch_swallow();
        return;
    }
    if (s_about) {
        about_tap(x, y);
        touch_swallow();
        return;
    }
    if (s_panel) {
        const int hit = ui_panel_at(x, y, W, H);
        if (hit == UI_PANEL_OUTSIDE || hit == UI_PANEL_CLOSE) s_panel = false;
        else if (hit == UI_PANEL_EXIT && feckless_launcher_present()) {
            ESP_LOGI(TAG, "exit to the launcher");
            feckless_launcher_exit();   /* the map ends here */
        } else if (hit >= 0) row_tap(hit);
        touch_swallow();
        return;
    }
    if (s_setup == SETUP_ACTIVE) {
        int bx, by, bw, bh;
        setup_box_rect(&bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh) {
            ESP_LOGI(TAG, "setup: closed by touch");
            portal_request_stop();
            touch_swallow();
            return;
        }
    }
    int dx, dy;
    if (ui_pan_cell(x, y, W, H, STATUS_H, &dx, &dy)) {
        if (dx || dy) pan_step(dx, dy);
        return;
    }
    switch (ui_button_at(x, y, W, H)) {
    case UI_BTN_CACHE:
        s_maps = true;          /* u-errant-0020: offline maps, the download page */
        touch_swallow();
        break;
    case UI_BTN_RX:
        s_rx = true;            /* u-errant-0021: the receiver page */
        touch_swallow();
        break;
    case UI_BTN_HOME:
        /* Harmless when already following, and deliberately still live:
         * it is what you press when unsure (original handleTouch()). */
        pan_reset();
        break;
    case UI_BTN_PINS:
        s_pins = true;
        s_pins_scroll = 0;
        touch_swallow();
        break;
    case UI_BTN_SET:
        s_panel = true;
        touch_swallow();
        break;
    case UI_BTN_SLEEP:
        screen_off();
        touch_swallow();
        break;
    default:
        break;
    }
}

/*
 * The receiver's rate and the parked dim, from the fix (0031):
 * original/tab5_map.cpp gnssRatePolicy() and applyIdleDim(), as
 * motion.h has them. The rate is FAST while the area cache walks, as
 * there while prefetching.
 */
static void motion_step(const gnss_fix_t *fix)
{
    static motion_rate_t rate;
    static motion_idle_t idle;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool busy = s_area.active;
    xSemaphoreGive(s_lock);

    const uint16_t want = motion_rate_want(gnss_coarse(fix), fix->mode, fix->speed_kmh, busy);
    const uint16_t set = motion_rate_step(&rate, want, gnss_rate_ms(), now);
    if (set) {
        gnss_set_rate_ms(set);
        ESP_LOGI(TAG, "gnss: rate %u ms (%.1f km/h, mode %d)", set, fix->speed_kmh, fix->mode);
    }

    /* src: original/compass.cpp compass_update(): 10 Hz. */
    static uint32_t imu_at;
    if (s_imu && now - imu_at >= HANDLING_PERIOD_MS) {
        int16_t ax, ay, az;
        imu_at = now;
        if (imu_read(&ax, &ay, &az)) handling_sample(&s_hand, ax, ay, az, now);
    }

    const handling_t *imu = s_imu ? &s_hand : NULL;
    const bool dim = !s_screen_off &&
                     motion_idle(&idle, now, s_touch_ms, gnss_coarse(fix) && fix->mode == 3,
                                 fix->lat, fix->lon, gnss_rate_ms(), imu);
    if (dim != s_idle_dim) {
        s_idle_dim = dim;
        s_dirty = true;
        /* Which way out, as the original's: a spurious "moved away" is a
         * receiver wandering, a spurious "handled" a threshold too low. */
        ESP_LOGI(TAG, "bright: idle dim %s%s", dim ? "on" : "off",
                 dim ? "" : motion_handled(imu, now) ? " (handled)" : " (moved away)");
    }
}

/* ---- Wi-Fi location (0035) ---- */

/* src: original/wifiloc.cpp WIFILOC_PATH, /wifiloc.csv; dotted and hidden
 * as everything else this keeps (0023), the original's adopted. */
#define WIFILOC_PATH    STORAGE_SD_MOUNT "/.aimless.wifiloc.csv"
#define WIFILOC_TMP     STORAGE_SD_MOUNT "/.aimless.wifiloc.tmp"
#define WIFILOC_OLD     STORAGE_SD_MOUNT "/wifiloc.csv"
/* src: chosen. The scan's buffers are static; this is the log and the
 * stdio calls. Its high-water mark is logged after the load. */
#define WIFILOC_STACK   (6144)
#define WIFILOC_PRIO    (2)
/* src: chosen, once a second: the original polled every loop, but its
 * gates are seconds wide. */
#define WIFILOC_POLL_MS (1000)
/* src: feckless-network-handler wifi.c SCAN_MAX_AP. */
#define WIFILOC_SEEN    (64)

static uint32_t ms_now(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* The file, a line at a time. A line longer than the buffer is skipped
 * whole, so one damaged row costs one record. */
static void wifiloc_load(void)
{
    static char line[192];
    file_adopt(WIFILOC_OLD, WIFILOC_PATH);
    FILE *f = fopen(WIFILOC_PATH, "r");
    if (!f) { ESP_LOGI(TAG, "wifiloc: no database yet, starting empty"); return; }
    if (!fgets(line, sizeof(line), f) || !wifiloc_header_ok(line)) {
        fclose(f);
        ESP_LOGW(TAG, "wifiloc: the header line is not ours; the file is ignored");
        return;
    }
    unsigned bad = 0;
    while (fgets(line, sizeof(line), f)) {
        const size_t n = strlen(line);
        if (n && line[n - 1] != '\n' && !feof(f)) {
            int c;
            while ((c = fgetc(f)) != EOF && c != '\n') {}
            bad++;
            continue;
        }
        if (line[0] == '\n' || line[0] == '\r' || !line[0]) continue;
        if (!wifiloc_parse(&s_wl, line)) bad++;
        if (s_wl.count >= s_wl.cap) break;
    }
    fclose(f);
    s_wl.dirty = 0;
    s_wl_count = s_wl.count;
    ESP_LOGI(TAG, "wifiloc: %u access points loaded%s", (unsigned)s_wl.count,
             bad ? ", some rows unreadable and skipped" : "");
}

/* Written whole to a second file and renamed over the first, as the
 * saved points are, so a cut mid-write leaves the old table. */
static void wifiloc_write(void)
{
    static char row[192];
    if (!s_wl.dirty) return;
    if (!storage_present(STORAGE_SD)) { s_wl.dirty = 0; return; }
    FILE *f = fopen(WIFILOC_TMP, "w");
    if (!f) { ESP_LOGW(TAG, "wifiloc: cannot write the card"); return; }
    bool ok = fprintf(f, "%s\n", WIFILOC_HEADER) > 0;
    for (uint32_t i = 0; ok && i < s_wl.count; i++) {
        if (wifiloc_format(&s_wl, i, row, sizeof(row)) < 0) continue;
        ok = fprintf(f, "%s\n", row) > 0;
    }
    if (fclose(f) != 0 || !ok) { remove(WIFILOC_TMP); ESP_LOGW(TAG, "wifiloc: write failed"); return; }
    remove(WIFILOC_PATH);
    if (rename(WIFILOC_TMP, WIFILOC_PATH) != 0) { ESP_LOGW(TAG, "wifiloc: rename failed"); return; }
    storage_mark_hidden(WIFILOC_PATH);
    ESP_LOGI(TAG, "wifiloc: %u access points written", (unsigned)s_wl.count);
    s_wl.dirty = 0;
}

/*
 * original/wifiloc.cpp wifiloc_poll() on a task of its own: a scan blocks
 * about four seconds, and waits out a join in progress, which the main
 * loop cannot. Learns with a fine fix, locates without one, writes when
 * due. The radio is whatever the network side has made it: with no
 * saved network it is not up, and nothing is scanned -- the original's
 * duty cycling of the station belonged to its Arduino Wi-Fi and is not
 * ported.
 */
static void wifiloc_task(void *arg)
{
    (void)arg;
    static wifi_seen_t seen[WIFILOC_SEEN];
    static wifiloc_ap_t aps[WIFILOC_SEEN];
    static wifiloc_plan_t plan;
    wifiloc_load();
    ESP_LOGI(TAG, "wifiloc task stack: %u bytes never used",
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    uint32_t last_write = 0;
    bool written = false, radio_said = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(WIFILOC_POLL_MS));
        if (s_wl_flush || wifiloc_write_due(&s_wl, ms_now(), last_write, written)) {
            s_wl_flush = false;
            wifiloc_write();
            last_write = ms_now();
            written = true;
        }
        if (!s_wl_on) continue;
        /* The area cache walks the link for minutes; a scan would cut in. */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const bool busy = s_area.active;
        xSemaphoreGive(s_lock);
        if (busy) continue;

        gnss_fix_t fix;
        gnss_get(&fix);
        const uint32_t t0 = ms_now();
        const wifiloc_why_t why = wifiloc_next(&plan, t0, gnss_fine(&fix), gnss_coarse(&fix),
                                               fix.speed_kmh, fix.lat, fix.lon, s_wl.count > 0);
        if (why == WIFILOC_IDLE) continue;

        const int n = wifi_scan_list_quiet(seen, WIFILOC_SEEN);
        if (n < 0) {
            if (!radio_said) ESP_LOGI(TAG, "wifiloc: no radio to scan with");
            radio_said = true;
            continue;
        }
        radio_said = false;
        for (int i = 0; i < n; i++) {
            memcpy(aps[i].bssid, seen[i].bssid, sizeof(aps[i].bssid));
            aps[i].rssi = seen[i].rssi;
        }
        if (why == WIFILOC_LEARN) {
            gnss_fix_t now;
            gnss_get(&now);
            if (!wifiloc_keep(fix.lat, fix.lon, t0, ms_now(), gnss_fine(&now), now.lat, now.lon)) {
                ESP_LOGI(TAG, "wifiloc: fix moved or was lost during the scan; discarded");
                continue;
            }
            int added, folded, mobile;
            wifiloc_learn(&s_wl, aps, n, now.lat, now.lon, &added, &folded, &mobile);
            s_wl_count = s_wl.count;
            if (added || folded)
                ESP_LOGI(TAG, "wifiloc: learned %d new, %d updated, %d newly mobile (%u total)",
                         added, folded, mobile, (unsigned)s_wl.count);
        } else {
            wifiloc_est_t e;
            if (wifiloc_locate(&s_wl, aps, n, &e)) {
                xSemaphoreTake(s_wl_lock, portMAX_DELAY);
                s_wl_est = e;
                s_wl_est_ms = ms_now();
                s_wl_est_ok = true;
                xSemaphoreGive(s_wl_lock);
                s_dirty = true;
                ESP_LOGI(TAG, "wifiloc: estimate %.5f %.5f from %d access points, spread %.0f m",
                         e.lat, e.lon, e.used, e.acc_m);
            } else {
                ESP_LOGI(TAG, "wifiloc: %d known access point%s in range, need %d; no estimate",
                         e.used, e.used == 1 ? "" : "s", WIFILOC_MIN_APS);
            }
        }
    }
}

/*
 * With no fix, a fresh estimate stands in for one, dressed as the
 * original's: coarse, so the map centres on it; 2D, so it is never fine
 * -- the marker is grey, no point is saved to it, the last position is
 * not kept from it. Its spread as an HDOP over 3, about 100 m reading 5.
 * No speed or course: nobody measured them. src: original/tab5_map.cpp's
 * `view`.
 */
static void wifiloc_view(const gnss_fix_t *fix, gnss_fix_t *view)
{
    s_estimated = false;
    if (gnss_coarse(fix) || !s_wl_on || !s_wl_lock) return;
    xSemaphoreTake(s_wl_lock, portMAX_DELAY);
    const bool ok = s_wl_est_ok && ms_now() - s_wl_est_ms <= WIFILOC_STALE_MS;
    const wifiloc_est_t e = s_wl_est;
    xSemaphoreGive(s_wl_lock);
    if (!ok) return;
    view->lat = e.lat;
    view->lon = e.lon;
    view->status = 'A';
    view->mode = 2;
    view->hdop = e.acc_m / 20.0 < 3.0 ? 3.0 : e.acc_m / 20.0;
    view->speed_kmh = 0;
    view->course = 0;
    s_estimated = true;
    s_est_acc = e.acc_m;
    s_est_used = e.used;
}

/*
 * The consistency checks (0033), every pass; trust.c runs them once per
 * solution. The RTC's time carried forward on uptime; set from NTP when
 * a sync lands, as the original's ntpPolicy() did, and never from GNSS,
 * or the clock check would compare GNSS time with itself.
 */
static void trust_step(const gnss_fix_t *fix)
{
    static bool synced;
    if (!synced && wifi_ntp_synced()) {
        synced = true;
        const int64_t now = (int64_t)time(NULL);
        if (rtc8130_write(now)) {
            s_rtc_epoch = now;
            s_rtc_at_us = esp_timer_get_time();
            ESP_LOGI(TAG, "rtc: set from NTP");
        }
    }
    const int64_t rtc = s_rtc_epoch ? s_rtc_epoch + (esp_timer_get_time() - s_rtc_at_us) / 1000000 : 0;
    /* 0035: the one check whose reference a transmitter does not control. */
    trust_wifi_t w;
    const trust_wifi_t *wifi = NULL;
    if (s_wl_lock && s_wl_on) {
        xSemaphoreTake(s_wl_lock, portMAX_DELAY);
        if (s_wl_est_ok) {
            w.lat = s_wl_est.lat;
            w.lon = s_wl_est.lon;
            w.acc_m = s_wl_est.acc_m;
            w.used = s_wl_est.used;
            w.age_ms = (uint32_t)(esp_timer_get_time() / 1000) - s_wl_est_ms;
            wifi = &w;
        }
        xSemaphoreGive(s_wl_lock);
    }
    if (trust_update(&s_trust, fix, (uint32_t)(esp_timer_get_time() / 1000), rtc, gnss_pps_interval(), wifi)) {
        s_dirty = true;
        char names[64];
        trust_text(&s_trust, names, sizeof(names));
        if (s_trust.level >= TRUST_ODD)
            ESP_LOGW(TAG, "trust: %s - %s",
                     s_trust.level == TRUST_BAD ? "MULTIPLE CHECKS FAILED" : "one check failed", names);
        else if (s_trust.level == TRUST_OK)
            ESP_LOGI(TAG, "trust: every check passes");
    }
}

/* ---- boot ---- */

void app_main(void)
{
    /* 0043: tie the ELF to the launcher's ABI and the two sections it
     * takes from; a launcher without one refuses it before any of this
     * runs. */
    feckless_abi_require();
    feckless_abi_require_storage();
    /* u-errant-0005: and to a box -- a launcher that would run it trusted
     * refuses it by this name; Avoidant's umode branch and this firmware's
     * standalone.c run it in one. A box has no network section yet, so the
     * map no longer requires it: absent.c is the network, down. */
    feckless_abi_require_box();
    /* 0061: and to NVS through the box (feckless-libs' u-feckless-0053),
     * for the language; a box without the section refuses the ELF. */
    feckless_abi_require_nvs();
    /* 0063: and to the network section, for feckless_fetch_*: the fonts'
     * download is the launcher's, over the launcher's network. The rest
     * of the map's network is still absent.c's. */
    feckless_abi_require_network();
    /* 0061: the translations, inflated before anything draws; then the
     * language they are drawn in. */
    i18n_init();
    lang_load();

    {
        const esp_app_desc_t *d = esp_app_get_description();
        ESP_LOGW(TAG, "=== Errant Moving Map === %s, IDF %s, built %s %s",
                 d ? d->version : "?", d ? d->idf_ver : "?",
                 d ? d->date : "?", d ? d->time : "?");
    }

    ESP_ERROR_CHECK(tab5io_init());
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(lcd_init(&panel));
    ESP_ERROR_CHECK(gfx_init(panel, LCD_H_RES, LCD_V_RES));
    gfx_set_rotation(VIEW_ROTATION);
    draw_message(same("Errant Moving Map"), _("looking for maps"));
    ESP_ERROR_CHECK(lcd_backlight_set(BACKLIGHT_PCT));
    s_backlight = BACKLIGHT_PCT;
    /* After the panel: the controller's reset is released with the
     * panel's (touch.h). Without touch the map runs; only setup by touch
     * is lost. */
    if (touch_init(tab5io_bus(), LCD_H_RES, LCD_V_RES) == ESP_OK)
        touch_set_rotation(VIEW_ROTATION);
    else
        ESP_LOGW(TAG, "no touch this boot");
    /* The RTC (0033), for the clock check. */
    trust_reset(&s_trust);
    if (rtc8130_init(tab5io_bus())) {
        int64_t t;
        if (rtc8130_read(&t)) {
            s_rtc_epoch = t;
            s_rtc_at_us = esp_timer_get_time();
            ESP_LOGI(TAG, "rtc: %lld", (long long)t);
        } else {
            ESP_LOGI(TAG, "rtc: present, not set; no clock check until NTP");
        }
    } else {
        ESP_LOGW(TAG, "rtc: not found; no clock check");
    }
    /* The accelerometer (0032), for the parked dim. Its image was
     * fetched when the firmware was built; without it, none. */
    {
        extern const uint8_t bmi270_start[] asm("_binary_bmi270_config_bin_start");
        extern const uint8_t bmi270_end[]   asm("_binary_bmi270_config_bin_end");
        s_imu = imu_begin(tab5io_bus(), bmi270_start, (size_t)(bmi270_end - bmi270_start));
    }
    /* The fuel gauge (0048), for the power off on a flat pack. Without
     * it the map runs as it did. */
    s_batt = battery_init(tab5io_bus()) == ESP_OK && battery_start() == ESP_OK;
    if (!s_batt) ESP_LOGW(TAG, "battery: no gauge; no power off on a flat pack");

    /* The render scratch and the grid's buffers, now rather than after
     * the card and the network, so the world can be drawn into one of
     * them while those come up (0020). */
    style_init(SUBTILE_PX, 0);
    if (maprender_init(&s_render, SUBTILE_PX, &MEM) != 0) {
        draw_message(_("Out of memory"), _("render scratch"));
        return;
    }
    uint16_t *bufs[GRID_COUNT];
    for (int i = 0; i < GRID_COUNT; i++) {
        bufs[i] = mem_big((size_t)SUBTILE_PX * SUBTILE_PX * sizeof(uint16_t));
        if (!bufs[i]) { draw_message(_("Out of memory"), _("tile buffers")); return; }
    }
    world_draw();
    draw_message(same("Errant Moving Map"), _("looking for maps"));

    /* 0043: the card, and a USB drive on the USB-A port, are the
     * launcher's, mounted before this runs -- standalone.c's when this is
     * the .bin. USB Ethernet registers its class after the port is up,
     * which the drivers allow: the port's power is cycled so a cable
     * already attached enumerates again and meets it. */
    wp_read();
    portal_init();
    net_start();

    /* The receiver searches while everything else comes up. */
    if (!gnss_start(GNSS_P4_RX_PIN, GNSS_P4_TX_PIN, GNSS_BAUD, GNSS_PPS_PIN, 0, 5))
        ESP_LOGE(TAG, "GNSS did not start");
    else if (xTaskCreatePinnedToCore(aop_boot_task, "aop", AOP_STACK, NULL, 1, NULL, 0) != pdPASS)
        ESP_LOGW(TAG, "aop: could not start; a cold start, as without it");

    /* The two seconds to ask for Wi-Fi setup, while the receiver and a
     * USB drive come up anyway. Before the radio is asked for, so the
     * first apply already knows whether the portal wants it, and the
     * background join does not start a scan the portal's would race. */
    setup_begin(setup_asked());
    draw_message(same("Errant Moving Map"), _("looking for maps"));
    /* The join runs on the network's own worker; this returns at once. */
    wifi_request_apply();

    /* Archives: the card is mounted by storage_init(); a USB drive takes
     * a few seconds to enumerate, so it is looked for a few times. None
     * is no longer the end: the network may have the tiles. */
    for (int tries = 0; tries < 4 && mapset_count(&s_set) == 0; tries++) {
        if (tries) vTaskDelay(pdMS_TO_TICKS(2000));
        scan_volume(STORAGE_SD);
        scan_volume(STORAGE_USB);
    }
    ESP_LOGI(TAG, "%d archive%s, %d grid piece%s", s_set.n, s_set.n == 1 ? "" : "s",
             s_set.grid ? s_set.grid->n : 0, s_set.grid && s_set.grid->n == 1 ? "" : "s");
    if (mapset_count(&s_set) == 0)
        draw_message(_("No maps on the card"),
                     _("Tiles will come from the network once there is one, and a fix."));

    /* The network's tile cache, on the card if there is one, else the
     * drive; without either, tiles are fetched every time. */
    {
        const storage_id_t where = storage_present(STORAGE_SD) ? STORAGE_SD : STORAGE_USB;
        char dir[48] = "";
        if (storage_present(where)) {
            char old[48];
            snprintf(dir, sizeof(dir), "%s" CACHE_SUBDIR, storage_mount_path(where));
            snprintf(old, sizeof(old), "%s" CACHE_OLD, storage_mount_path(where));
            file_adopt(old, dir);
        }
        netremote_init(dir[0] ? dir : "/nowhere", &MEM);
        /* u-errant-0022: the RTC's date for the network's build, so it is
         * not left waiting for a fix or SNTP indoors -- both of which it
         * otherwise needs before it opens any build, tiles and the maps
         * page's download alike. A later fix or SNTP date replaces it. */
        if (s_rtc_epoch > 0) {
            const time_t t = (time_t)(s_rtc_epoch + (esp_timer_get_time() - s_rtc_at_us) / 1000000);
            struct tm tm;
            gmtime_r(&t, &tm);
            if (bd_year_plausible(tm.tm_year + 1900)) {
                netremote_set_today(bd_days(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday));
                ESP_LOGI(TAG, "net: today %04d-%02d-%02d from the RTC", tm.tm_year + 1900,
                         tm.tm_mon + 1, tm.tm_mday);
            }
        }
        /* netremote_init() made it if it was not there. */
        if (dir[0]) storage_mark_hidden(dir);
    }

    mapview_init(&s_view, src_draw, NULL, bufs, VIEW_ZOOM, style_background());
    /* The overview's two buffers, 512 KB each. Without them the map runs
     * as before, blank where a tile is missing. */
    {
        uint16_t *cz_a = mem_big((size_t)COARSE_PX * COARSE_PX * sizeof(uint16_t));
        uint16_t *cz_b = mem_big((size_t)COARSE_PX * COARSE_PX * sizeof(uint16_t));
        if (cz_a && cz_b) mapview_set_coarse(&s_view, cz_a, cz_b);
        else ESP_LOGW(TAG, "no overview: out of PSRAM");
    }
    /* The place indexes, 8 KB each (0030). Without them, no place names. */
    {
        bool ok = true;
        for (int i = 0; i < 2; i++) {
            ok &= (s_pidx[i] = mem_big(sizeof(places_index_t))) != NULL;
            ok &= (s_pidx_w[i] = mem_big(sizeof(places_index_t))) != NULL;
        }
        if (!ok) {
            s_pidx[0] = NULL;
            ESP_LOGW(TAG, "no place names: out of PSRAM");
        }
    }
    /* A label set for each tile buffer, 2.5 KB each (0029). Without
     * them the map runs as before, with no names. */
    {
        maplabel_set_t *sets[GRID_COUNT];
        bool ok = true;
        for (int i = 0; i < GRID_COUNT; i++) ok &= (sets[i] = mem_big(sizeof(maplabel_set_t))) != NULL;
        if (ok) mapview_set_labels(&s_view, sets);
        else ESP_LOGW(TAG, "no labels: out of PSRAM");
    }
    ESP_LOGI(TAG, "%d tiles of %d px in PSRAM; %u KB PSRAM, %u KB internal left",
             GRID_COUNT, SUBTILE_PX,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

    s_lock = xSemaphoreCreateMutex();

    /* Before a fix, the last known position, so the map that comes up is
     * the one around where the device was (original map_seed_position());
     * without a marker, since it is not where anyone is now. Without one,
     * nowhere: the world stays up until the fix. 0021: this was the
     * first archive's centre, which put a stranger's city on the screen
     * between the world and the fix. */
    {
        double lat, lon;
        if (lastfix_read(&lat, &lon)) {
            mapview_centre(&s_view, lat, lon);
            s_sun_lat = lat;
            s_sun_lon = lon;
            s_sun_have = true;
            ESP_LOGI(TAG, "seeded at %.4f,%.4f from the last known position", lat, lon);
        }
    }

    if (xTaskCreatePinnedToCore(render_task, "render", RENDER_STACK, NULL,
                                RENDER_PRIO, NULL, RENDER_CORE) != pdPASS) {
        draw_message(_("Out of memory"), _("render task"));
        return;
    }
    /* Wi-Fi location (0035): 768 KB of PSRAM, and a task of its own. */
    {
        wifiloc_rec_t *tab = mem_big((size_t)WIFILOC_MAX * sizeof(wifiloc_rec_t));
        s_wl_lock = xSemaphoreCreateMutex();
        if (tab && s_wl_lock) {
            wifiloc_init(&s_wl, tab, WIFILOC_MAX);
            s_wl_ready = true;
            if (xTaskCreate(wifiloc_task, "wifiloc", WIFILOC_STACK, NULL, WIFILOC_PRIO, NULL) != pdPASS) {
                s_wl_ready = false;
                ESP_LOGW(TAG, "wifiloc: no task");
            }
        } else {
            ESP_LOGW(TAG, "wifiloc: no PSRAM for the table");
        }
    }

    gnss_fix_t fix;
    int64_t last_draw = 0, last_log = 0;
    for (;;) {
        gnss_get(&fix);
        /* 0035: what the map is shown, which is not always what the
         * receiver said -- `fix` stays the receiver's, for everything
         * that wants a real one. */
        gnss_fix_t view = fix;
        wifiloc_view(&fix, &view);
        if (gnss_coarse(&view)) {
            const merc_pt_t p = merc_from_ll(view.lat, view.lon, VIEW_ZOOM);
            s_mark_x = p.x;
            s_mark_y = p.y;
            s_mark_ok = true;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            s_place_wx = p.x;
            s_place_wy = p.y;
            s_place_at = true;
            xSemaphoreGive(s_lock);
            /* While panned the view stays where the pan put it; the
             * marker moves on its own (original/README.md). */
            if (!s_panning) {
                xSemaphoreTake(s_lock, portMAX_DELAY);
                mapview_centre_tiles(&s_view, p.x, p.y);
                xSemaphoreGive(s_lock);
            }
        }
        /* Today's date, for finding a daily build without SNTP. */
        if (fix.status == 'A') netremote_set_today(bd_from_ddmmyy(fix.date));

        sentence_rate();
        setup_step();
        wf_step();            /* u-errant-0015 */
        maps_step();          /* u-errant-0019 */
        ui_touch(&fix);
        motion_step(&fix);
        trust_step(&fix);
        lastfix_keep(&fix);
        lowbatt_step(&fix);   /* 0048 */
        fonts_step();         /* 0063 */
        ttff_report(&fix);
        aop_keep(&fix);

        const int64_t now = esp_timer_get_time();
        if (s_dirty || now - last_draw >= 1000000) {
            daylight(&view);
            s_dirty = false;
            draw(&view);
            last_draw = now;
        }
        if (now - last_log >= 10000000) {
            netremote_stats_t ns;
            netremote_stats(&ns);
            char route[64];
            net_route_describe(route, sizeof(route));
            char rate[32];   /* GCC sizes %d for any int: 25 with the words */
            if (s_sent_per_min < 0) snprintf(rate, sizeof(rate), "? sentences/min");
            else snprintf(rate, sizeof(rate), "%d sentences/min", s_sent_per_min);
            ESP_LOGI(TAG, "fix %c mode %d, %d sats, HDOP %.1f, %s, PPS %u",
                     fix.status, fix.mode, fix.sats, fix.hdop, rate,
                     (unsigned)gnss_pps_count());
            /* The largest jolt in the last 10 s, for setting handling.h's
             * thresholds against this board (0032). */
            if (s_imu)
                ESP_LOGI(TAG, "imu: peak %.0f counts (handled over %.0f, stirred over %.0f)",
                         handling_peak_take(&s_hand), HANDLING_MOTION_COUNTS, HANDLING_STIR_COUNTS);
            ESP_LOGI(TAG, "net %s, build %s%s, %u requests (%u connections, %u failed), "
                          "%u KB, last %u ms; tiles %u cache, %u card, %u network, %u errors",
                     route, ns.build[0] ? ns.build : "none", ns.open ? " open" : "",
                     (unsigned)ns.requests, (unsigned)ns.fresh, (unsigned)ns.failed,
                     (unsigned)(ns.bytes / 1024), (unsigned)ns.last_ms,
                     (unsigned)s_src.st.cache_hits, (unsigned)s_src.st.local_hits,
                     (unsigned)s_src.st.net_hits, (unsigned)s_src.st.errors);
            last_log = now;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
