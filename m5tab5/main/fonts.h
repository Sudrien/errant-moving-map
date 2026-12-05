/*
 * fonts.h -- the fonts on the card (0063), with feckless-libs'
 * CONFIG_FECKLESS_GFX_FONT_FILES. Defeatist's fonts.h (its 8149).
 *
 * The firmware draws Latin from a small table built in, and the map's
 * own words in every language from another (uifont, the .bin's); a place
 * name in Cyrillic, Greek, kana, CJK, Hangul or Arabic is drawn from the
 * PSF2 files in FONTS_SUBDIR on the SD card (feckless's gfx_fontfiles.h
 * lists them). This loads them when the card is there, and when a
 * character in none of the tables is drawn while one is missing, asks
 * whether to fetch them from the feckless release this build was made
 * against.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Shared by any feckless app, so one download serves them all:
 * Defeatist's directory. */
#define FONTS_SUBDIR "/.feckless/fonts"

/*
 * Call from the loop every pass; it does its work once a second. On the
 * card going in it checks the files there against this build's sizes and
 * sha256s, removes stale ones, and loads the rest; on it coming out it
 * forgets them. True, with a line for the setup box, when a download has
 * ended and the reader should be told how it went.
 */
bool fonts_poll(const char **msg);

/* Should the prompt be up: a character was drawn that no table has, some
 * file is missing, the card is in, no download is running and the reader
 * has not said "Not now" this boot. */
bool fonts_should_ask(void);

/* The prompt's answers. Download fetches every file that is missing or
 * stale, one at a time, then loads them; "Not now" stops asking until
 * the next boot. */
void fonts_download(void);
void fonts_not_now(void);

/* What the files not loaded weigh, in KB rounded up, for the prompt. */
unsigned fonts_missing_kb(void);

/* A download of the fonts is running. */
bool fonts_busy(void);
