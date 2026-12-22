/*
 * latin.c -- see latin.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "latin.h"

/* U+00C0..U+024F with their marks removed, from Python's unicodedata NFD
 * (and the few with no decomposition by hand: AE O-stroke D-stroke L-stroke
 * sharp-s thorn...). '*' is not a letter. */
static const char kLatin[] =
    "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo*ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi**JjKkkLlLlLl*"
    "*LlNnNnNn*NnOoOoOoOoRrRrRrSsSsSsSsTtTt**UuUuUuUuUuUuWwYyYZzZzZzs"
    "********************************Oo*************Uu***************"
    "*************AaIiOoUuUuUuUuUu*AaAa****GgKkOoOo**j***Gg**NnAa****"
    "AaAaEeEeIiIiOoOoRrRrUuUuSsTt**Hh******AaEeOoOoOoOoYy************"
    "****************";

char latin_base(uint32_t cp)
{
    if (cp < 0xc0 || cp >= 0xc0 + sizeof(kLatin) - 1) return 0;
    const char c = kLatin[cp - 0xc0];
    return c == '*' ? 0 : c;
}
