/*
 * batttext.h -- the battery, as words at the right end of the status
 * line (0060), in Defeatist's words (its ui.c, 5285 and 6012):
 *
 *   NO BATT     no pack fitted, running from USB-C (battery_external())
 *   BATT        a gauge with no reading yet: no made-up number
 *   CHARGED     full (100%), whether or not anything flows in
 *   CHRG N%     current flowing into the pack
 *   BATT N%     on the pack
 *
 * Free of ESP-IDF; host-tested.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

/* How it is drawn: Defeatist's colours, green while power comes in or the
 * pack is full, red at BATTTEXT_LOW_PCT and under, dark grey with no pack. */
typedef enum { BATTTEXT_PLAIN, BATTTEXT_CHARGE, BATTTEXT_LOW, BATTTEXT_NONE } batttext_kind_t;

/* src: defeatist-music-player-for-m5tab5 ui.c BATT_LOW_PCT. */
#define BATTTEXT_LOW_PCT  (20)

/* pct: battery_pct(), 0-100 or -1 for no reading. */
batttext_kind_t batttext(int pct, bool charging, bool external, char *out, size_t n);
/* 0062: the same, its words through tr (i18n.h), for the screen;
 * Defeatist's translations of them. */
batttext_kind_t batttext_tr(int pct, bool charging, bool external,
                            const char *(*tr)(const char *), char *out, size_t n);
