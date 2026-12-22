/*
 * latin.h -- a Latin letter without its marks, for a font and a search
 * that have only ASCII.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The ASCII letter for a code point in U+00C0..U+024F, in its own case;
 * 0 for one that has none, and outside the range. */
char latin_base(uint32_t cp);

#ifdef __cplusplus
}
#endif
