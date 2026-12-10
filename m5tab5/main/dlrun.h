/*
 * dlrun.h -- maps downloaded on the device (u-errant-0019): "around
 * here", the four grid pieces nearest a place, cut from the network's
 * build (netremote.h) by dlpiece.c into the card's 8/<x>/ folders, on a
 * task of its own while the map goes on.
 *
 * As the CardputerZero's download page has it: a piece already on the
 * card for this build's date is not fetched again, so the same download
 * again carries on where it stopped; one cut short is removed, the ones
 * finished are kept. A finished piece is handed to the map by
 * dlrun_take_new(), so it is drawn without a restart.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DLRUN_PIECES    (4)

typedef enum {
    DLRUN_IDLE = 0,
    DLRUN_RUNNING,
    DLRUN_DONE,
    DLRUN_FAILED,
    DLRUN_CANCELLED,
} dlrun_phase_t;

/* A snapshot, every field a value. */
typedef struct {
    dlrun_phase_t phase;
    int      piece;             /* 0..DLRUN_PIECES-1, the one under way */
    int      got, skipped;      /* pieces written; already there */
    uint64_t done, total;       /* the piece under way's tile bytes */
    uint64_t bytes;             /* every piece written so far */
    uint32_t xs[DLRUN_PIECES], ys[DLRUN_PIECES];
    char     build[16];
    char     msg[96];           /* why it failed */
} dlrun_state_t;

/* The four pieces round (lat, lon), from build `build` (an archive name:
 * YYYYMMDD, or "v4"), named for map data of `date` (YYYYMMDD), into the
 * card. False if one is already running, the date is 0, or no task could
 * start. */
bool dlrun_start(double lat, double lon, const char *build, uint32_t date);

/* Ask it to stop; the piece under way is removed. */
void dlrun_cancel(void);

void dlrun_state(dlrun_state_t *out);

/* A piece finished since the last call: its folder-relative name
 * ("8-x-y_12-14_date.pmtiles"), for mapgrid_add_name(). False when none. */
bool dlrun_take_new(char *name, int cap);

#ifdef __cplusplus
}
#endif
