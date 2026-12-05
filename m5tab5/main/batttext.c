/*
 * batttext.c -- see batttext.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "batttext.h"

#include <stdio.h>

batttext_kind_t batttext(int pct, bool charging, bool external, char *out, size_t n)
{
    if (external) { snprintf(out, n, "NO BATT"); return BATTTEXT_NONE; }
    if (pct < 0)  { snprintf(out, n, "BATT"); return BATTTEXT_PLAIN; }
    /* Defeatist's 6012: full first, so never "CHRG 100%" */
    if (pct >= 100) { snprintf(out, n, "CHARGED"); return BATTTEXT_CHARGE; }
    if (charging) { snprintf(out, n, "CHRG %d%%", pct); return BATTTEXT_CHARGE; }
    snprintf(out, n, "BATT %d%%", pct);
    return pct <= BATTTEXT_LOW_PCT ? BATTTEXT_LOW : BATTTEXT_PLAIN;
}
