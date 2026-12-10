/*
 * builddate.h -- the date arithmetic that finds a Protomaps daily build.
 *
 * original/netsource.cpp's date helpers, as a header so the host test
 * reaches them. Protomaps keeps about a week of daily builds, named
 * YYYYMMDD.pmtiles; the device probes backwards from today's UTC date,
 * which it has from GNSS (RMC's DDMMYY) or from SNTP, whichever comes
 * first.
 *
 * Days are counted from 1970-01-01. Only differences matter.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* src: Howard Hinnant's days_from_civil, as original/netsource.cpp
 * epoch_days(), shifted to count from 1970. */
static inline int32_t bd_days(int y, int m, int d)
{
    if (m <= 2) { y -= 1; m += 12; }
    const int32_t era = (y >= 0 ? y : y - 399) / 400;
    const int32_t yoe = y - era * 400;
    const int32_t doy = (153 * (m - 3) + 2) / 5 + d - 1;
    const int32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* The inverse; original/netsource.cpp days_to_ymd(). */
static inline void bd_ymd(int32_t days, int *y, int *m, int *d)
{
    const int32_t z = days + 719468;
    const int32_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int32_t doe = z - era * 146097;
    const int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int32_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

/*
 * Today from RMC's date field, DDMMYY. 0 if it is not a date, or is
 * outside the years a build can exist in -- the original's backstop
 * against a receiver that has not yet decoded the almanac's week number,
 * which reports a date decades out.
 */
static inline int32_t bd_from_ddmmyy(const char *s)
{
    for (int i = 0; i < 6; i++)
        if (!s || s[i] < '0' || s[i] > '9') return 0;
    const int d = (s[0] - '0') * 10 + (s[1] - '0');
    const int m = (s[2] - '0') * 10 + (s[3] - '0');
    const int y = 2000 + (s[4] - '0') * 10 + (s[5] - '0');
    if (d < 1 || d > 31 || m < 1 || m > 12) return 0;
    /* src: original/netsource.cpp netsource_set_date_from_clock(), whose
     * plausible years are 2026..2036. */
    if (y < 2026 || y > 2036) return 0;
    return bd_days(y, m, d);
}

/* The same bound for a year from the system clock. */
static inline bool bd_year_plausible(int y) { return y >= 2026 && y <= 2036; }

/* A build name, YYYYMMDD, for `days`; false if it would not be eight
 * digits. */
static inline bool bd_name(int32_t days, char out[9])
{
    int y, m, d;
    bd_ymd(days, &y, &m, &d);
    if (y < 1970 || y > 9999) return false;
    /* Room for any int in each field: GCC's -Wformat-truncation, an
     * error in the IDF build, cannot see the ranges bd_ymd() keeps to. */
    char tmp[40];
    const int n = snprintf(tmp, sizeof(tmp), "%04d%02d%02d", y, m, d);
    if (n != 8) return false;
    memcpy(out, tmp, 9);
    return true;
}

/* A build name's date; 0 if it is not YYYYMMDD (a pinned version, say). */
static inline int32_t bd_parse_name(const char *s)
{
    for (int i = 0; i < 8; i++)
        if (!s || s[i] < '0' || s[i] > '9') return 0;
    if (s[8]) return 0;
    const int y = (s[0]-'0')*1000 + (s[1]-'0')*100 + (s[2]-'0')*10 + (s[3]-'0');
    const int m = (s[4]-'0')*10 + (s[5]-'0');
    const int d = (s[6]-'0')*10 + (s[7]-'0');
    if (m < 1 || m > 12 || d < 1 || d > 31) return 0;
    return bd_days(y, m, d);
}

/*
 * Which build to open, the decision netremote_update() makes (0019).
 *
 *   BD_PINNED       ERRANT_PINNED_BUILD is set: that, always
 *   BD_RECORDED     the one in build.txt
 *   BD_DISCOVER     probe back from today for the newest
 *   BD_WAIT_DATE    a probe is needed and there is no date yet
 *
 * The recorded build is kept for REFRESH_DAYS after it was adopted, as
 * the original did, so its tile cache stays good -- unless the server
 * has said it is gone (HTTP 404). Protomaps keeps only a recent run of
 * daily builds, so a card that has been in a drawer for two months holds
 * the name of one that no longer exists, and before 0019 it asked for it
 * every 30 s and was refused every time.
 *
 * `adopted` 0 is "not known": a build.txt from the original, whose day
 * count was from year 0, or one saved before there was a date. Its age
 * is then the build's own date, from its name, which is older than its
 * adoption and so never younger than the truth.
 */
typedef enum { BD_PINNED = 0, BD_RECORDED, BD_DISCOVER, BD_WAIT_DATE } bd_choice_t;

/* The map data's date, YYYYMMDD, from a PMTiles archive's metadata JSON
 * (n bytes, not NUL-terminated): the OpenStreetMap replication time that
 * planetiler writes, as plan_extracts.py's and the maps page's
 * data_date(). 0 when it has none. A pinned build named "v4" has no date
 * in its name, and the pieces downloaded from it need one. */
static inline uint32_t bd_meta_date(const char *js, size_t n)
{
    static const char *const keys[] = { "\"planetiler:osm:osmosisreplicationtime\"",
                                        "\"osm:replication_time\"" };
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
        const size_t kl = strlen(keys[k]);
        for (size_t i = 0; i + kl <= n; i++) {
            if (memcmp(js + i, keys[k], kl) != 0) continue;
            size_t j = i + kl;
            while (j < n && (js[j] == ' ' || js[j] == ':' || js[j] == '\t')) j++;
            if (j >= n || js[j] != '"' || j + 11 > n) break;
            const char *d = js + j + 1;    /* YYYY-MM-DD */
            int ok = d[4] == '-' && d[7] == '-';
            for (int c = 0; ok && c < 10; c++)
                if (c != 4 && c != 7 && (d[c] < '0' || d[c] > '9')) ok = 0;
            if (!ok) break;
            const uint32_t y = (uint32_t)((d[0]-'0')*1000 + (d[1]-'0')*100 + (d[2]-'0')*10 + (d[3]-'0'));
            const uint32_t m = (uint32_t)((d[5]-'0')*10 + (d[6]-'0'));
            const uint32_t dd = (uint32_t)((d[8]-'0')*10 + (d[9]-'0'));
            if (!bd_year_plausible((int)y) || m < 1 || m > 12 || dd < 1 || dd > 31) break;
            return y * 10000 + m * 100 + dd;
        }
    }
    return 0;
}

static inline bd_choice_t bd_choose(bool pinned, const char *recorded, bool gone,
                                    int32_t today, int32_t adopted, int refresh_days)
{
    if (pinned) return BD_PINNED;
    const bool have = recorded && recorded[0];
    if (have && !gone) {
        const int32_t since = adopted ? adopted : bd_parse_name(recorded);
        /* No date, or no way to age it: keep it rather than strand the
         * cache waiting for a probe that needs a date too. */
        if (!today || !since || today - since < refresh_days) return BD_RECORDED;
    }
    return today ? BD_DISCOVER : BD_WAIT_DATE;
}
