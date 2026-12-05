/*
 * batttext.c -- see batttext.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include "batttext.h"

#include <stdio.h>

#include "i18n.h"           /* 0062: N_() and i18n_tr_t only; no table */

batttext_kind_t batttext(int pct, bool charging, bool external, char *out, size_t n)
{
    return batttext_tr(pct, charging, external, NULL, out, n);
}

batttext_kind_t batttext_tr(int pct, bool charging, bool external, i18n_tr_t tr,
                            char *out, size_t n)
{
    if (external) { snprintf(out, n, "%s", I18N_TR(tr, N_("NO BATT"))); return BATTTEXT_NONE; }
    if (pct < 0)  { snprintf(out, n, "%s", I18N_TR(tr, N_("BATT"))); return BATTTEXT_PLAIN; }
    /* Defeatist's 6012: full first, so never "CHRG 100%" */
    if (pct >= 100) { snprintf(out, n, "%s", I18N_TR(tr, N_("CHARGED"))); return BATTTEXT_CHARGE; }
    if (charging) { snprintf(out, n, I18N_TR(tr, N_("CHRG %d%%")), pct); return BATTTEXT_CHARGE; }
    snprintf(out, n, I18N_TR(tr, N_("BATT %d%%")), pct);
    return pct <= BATTTEXT_LOW_PCT ? BATTTEXT_LOW : BATTTEXT_PLAIN;
}
