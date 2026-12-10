/*
 * dlrun.c -- see dlrun.h.
 *
 * The reads are netremote.c's: byte ranges over one kept-alive TLS
 * connection, a fresh one tried once when a kept one fails, spaced as
 * the original spaced them. A connection of its own, so the map's tiles
 * and this do not wait on each other.
 *
 * SPDX-License-Identifier: MIT
 */
#include "dlrun.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "dlpiece.h"
#include "ethernet.h"           /* net_online() */
#include "sdkconfig.h"
#include "storage.h"

static const char *TAG = "dlrun";

/* src: netremote.c's HTTP_TIMEOUT_MS and REQUEST_GAP_MS. */
#define HTTP_TIMEOUT_MS     (15000)
#define REQUEST_GAP_MS      (150)
#define KEEPALIVE_IDLE_MS   (20000)
/* src: chosen. dlpiece's directory walk and data copy, on the box's
 * stack; its buffers are malloc's. */
#define DL_STACK            (8192)
#define DL_PRIO             (2)
#define NEW_MAX             (DLRUN_PIECES)

static SemaphoreHandle_t s_mu;
static dlrun_state_t     s_st;
static uint32_t          s_date;    /* the pieces' data date */
static volatile bool     s_stop;
static double            s_lat, s_lon;
static char              s_new[NEW_MAX][48];
static int               s_new_n;

static esp_http_client_handle_t s_http;
static char    s_url[160];
static int64_t s_last_req;

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static void lock(void)   { xSemaphoreTake(s_mu, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mu); }

/* ---- reading -------------------------------------------------------------- */

static void conn_drop(void)
{
    if (s_http) esp_http_client_cleanup(s_http);
    s_http = NULL;
}

static int range_once(uint64_t off, uint32_t len, uint8_t *dst, bool *reused)
{
    if (s_http && now_ms() - s_last_req > KEEPALIVE_IDLE_MS) conn_drop();
    *reused = s_http != NULL;
    if (!s_http) {
        esp_http_client_config_t cfg = {
            .url = s_url,
            .timeout_ms = HTTP_TIMEOUT_MS,
            .keep_alive_enable = true,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .buffer_size = 4096,
        };
        s_http = esp_http_client_init(&cfg);
        if (!s_http) return -1;
    }
    char range[64];
    snprintf(range, sizeof(range), "bytes=%llu-%llu", (unsigned long long)off,
             (unsigned long long)(off + len - 1));
    esp_http_client_set_header(s_http, "Range", range);
    if (esp_http_client_open(s_http, 0) != ESP_OK) { conn_drop(); return -1; }
    const int64_t clen = esp_http_client_fetch_headers(s_http);
    const int code = esp_http_client_get_status_code(s_http);
    if (code != 206 || (clen >= 0 && clen != (int64_t)len)) {
        ESP_LOGW(TAG, "range %llu+%u: HTTP %d, %lld bytes", (unsigned long long)off, (unsigned)len,
                 code, (long long)clen);
        conn_drop();
        return -1;
    }
    uint32_t got = 0;
    while (got < len) {
        const int n = esp_http_client_read(s_http, (char *)dst + got, (int)(len - got));
        if (n <= 0) break;
        got += (uint32_t)n;
    }
    s_last_req = now_ms();
    if (got != len || !esp_http_client_is_complete_data_received(s_http)) {
        conn_drop();
        return -1;
    }
    return 0;
}

static int net_read(void *ctx, uint64_t off, uint32_t len, uint8_t *dst)
{
    (void)ctx;
    if (s_stop || !net_online()) return -1;
    const int64_t since = now_ms() - s_last_req;
    if (s_last_req && since < REQUEST_GAP_MS) vTaskDelay(pdMS_TO_TICKS(REQUEST_GAP_MS - since));
    bool reused;
    int r = range_once(off, len, dst, &reused);
    if (r != 0 && reused && !s_stop) {
        conn_drop();
        r = range_once(off, len, dst, &reused);
    }
    return r;
}

static bool progress(void *ctx, uint64_t done, uint64_t total)
{
    (void)ctx;
    lock();
    s_st.done = done;
    s_st.total = total;
    unlock();
    return !s_stop;
}

/* ---- the task ------------------------------------------------------------- */

static void finish(dlrun_phase_t phase, const char *msg)
{
    lock();
    s_st.phase = phase;
    snprintf(s_st.msg, sizeof(s_st.msg), "%s", msg ? msg : "");
    unlock();
}

static void dl_task(void *arg)
{
    (void)arg;
    static dlpiece_src_t src;
    /* sized for the longest name: "/sd/maps/" + 63 + ".part" */
    static char err[96], path[128], part[136], folder[80], name[64];
    char build[16];
    lock();
    snprintf(build, sizeof(build), "%s", s_st.build);
    unlock();
    const uint32_t date = s_date;
    snprintf(s_url, sizeof(s_url), "%s%s.pmtiles", CONFIG_ERRANT_TILE_BASE, build);
    ESP_LOGI(TAG, "around %.4f,%.4f from %s", s_lat, s_lon, s_url);

    if (dlpiece_open(&src, net_read, NULL, err, sizeof(err)) != 0) {
        ESP_LOGW(TAG, "%s", err);
        finish(s_stop ? DLRUN_CANCELLED : DLRUN_FAILED, err);
        goto out;
    }
    static const uint8_t zooms[2] = { 12, 14 };
    for (int i = 0; i < DLRUN_PIECES; i++) {
        const uint32_t x = s_st.xs[i], y = s_st.ys[i];
        lock();
        s_st.piece = i;
        s_st.done = s_st.total = 0;
        unlock();
        dlpiece_name(name, sizeof(name), x, y, date);
        snprintf(path, sizeof(path), STORAGE_SD_MOUNT "/maps/%s", name);
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size > 0) {
            ESP_LOGI(TAG, "%s: already on the card", name);
            lock();
            s_st.skipped++;
            unlock();
            continue;
        }
        mkdir(STORAGE_SD_MOUNT "/maps", 0775);
        mkdir(STORAGE_SD_MOUNT "/maps/8", 0775);
        dlpiece_folder(name, sizeof(name), x);
        snprintf(folder, sizeof(folder), STORAGE_SD_MOUNT "/maps/%s", name);
        mkdir(folder, 0775);
        snprintf(part, sizeof(part), "%s.part", path);
        FILE *f = fopen(part, "wb");
        if (!f) {
            finish(DLRUN_FAILED, "could not write the card");
            goto close;
        }
        dlpiece_result_t res;
        const int64_t t0 = now_ms();
        const int rc = dlpiece_cut(&src, x, y, zooms, 2, f, progress, NULL, &res, err, sizeof(err));
        const bool closed = fclose(f) == 0;
        if (rc != 0 || !closed) {
            remove(part);
            ESP_LOGW(TAG, "8/%u/%u: %s", (unsigned)x, (unsigned)y, rc ? err : "close failed");
            finish(s_stop ? DLRUN_CANCELLED : DLRUN_FAILED, rc ? err : "could not write the card");
            goto close;
        }
        remove(path);
        if (rename(part, path) != 0) {
            remove(part);
            finish(DLRUN_FAILED, "could not rename the piece");
            goto close;
        }
        ESP_LOGI(TAG, "8/%u/%u: %u tiles, %u stored, %.1f MB in %lld s", (unsigned)x, (unsigned)y,
                 (unsigned)res.tiles, (unsigned)res.blobs, res.bytes / 1048576.0,
                 (long long)((now_ms() - t0) / 1000));
        dlpiece_name(name, sizeof(name), x, y, date);
        lock();
        s_st.got++;
        s_st.bytes += res.bytes;
        if (s_new_n < NEW_MAX) snprintf(s_new[s_new_n++], sizeof(s_new[0]), "%s", strrchr(name, '/') + 1);
        unlock();
    }
    finish(DLRUN_DONE, NULL);
close:
    dlpiece_close(&src);
out:
    conn_drop();
    vTaskDelete(NULL);
}

/* ---- the interface -------------------------------------------------------- */

bool dlrun_start(double lat, double lon, const char *build, uint32_t date)
{
    if (!s_mu) s_mu = xSemaphoreCreateMutex();
    if (!s_mu || !build || !build[0] || !date) return false;
    lock();
    if (s_st.phase == DLRUN_RUNNING) { unlock(); return false; }
    memset(&s_st, 0, sizeof(s_st));
    s_st.phase = DLRUN_RUNNING;
    snprintf(s_st.build, sizeof(s_st.build), "%s", build);
    dlpiece_around(lat, lon, s_st.xs, s_st.ys);
    unlock();
    s_lat = lat;
    s_lon = lon;
    s_date = date;
    s_stop = false;
    if (xTaskCreate(dl_task, "dlrun", DL_STACK, NULL, DL_PRIO, NULL) != pdPASS) {
        finish(DLRUN_FAILED, "no memory to start");
        return false;
    }
    return true;
}

void dlrun_cancel(void) { s_stop = true; }

void dlrun_state(dlrun_state_t *out)
{
    if (!s_mu) { memset(out, 0, sizeof(*out)); return; }
    lock();
    *out = s_st;
    unlock();
}

bool dlrun_take_new(char *name, int cap)
{
    if (!s_mu) return false;
    lock();
    const bool any = s_new_n > 0;
    if (any) {
        snprintf(name, (size_t)cap, "%s", s_new[0]);
        memmove(s_new[0], s_new[1], sizeof(s_new[0]) * (size_t)(NEW_MAX - 1));
        s_new_n--;
    }
    unlock();
    return any;
}
