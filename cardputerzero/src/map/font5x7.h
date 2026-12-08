/*
 * font5x7.h -- printable ASCII as 5 x 7 cells, one byte per column, bit 0
 * the top row. The classic HD44780-style shapes, typed in here; a 6 x 8
 * advance with the gap. Anything outside 0x20-0x7e draws as '?'.
 *
 * The Tab5 draws with feckless_graphics_handler's Ark12. Here the
 * template's FreeType fonts draw the UI; this draws the map's own place
 * names into the map buffer, where at 320 x 170 a 12 px font is a third
 * of the width in a dozen characters.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FONT_W      (5)
#define FONT_H      (7)
#define FONT_ADV    (6)     /* src: FONT_W + one column of gap */
#define FONT_LINE   (8)     /* src: FONT_H + one row of gap */

extern const uint8_t FONT5X7[95][5];

#ifdef __cplusplus
}
#endif
