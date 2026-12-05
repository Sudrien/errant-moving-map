/*
 * batttexttest.c -- main/batttext.c: the battery's words on the status
 * line, Defeatist's (0060).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>

#include "batttext.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; \
    printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* 0062: a stand-in translator, Defeatist's Japanese for the words. */
static const char *ja(const char *s)
{
    if (!strcmp(s, "BATT %d%%")) return "電池 %d%%";
    if (!strcmp(s, "CHRG %d%%")) return "充電 %d%%";
    if (!strcmp(s, "NO BATT")) return "電池なし";
    return s;
}

int main(void)
{
    static const struct { int pct; bool chg, ext; const char *text; batttext_kind_t k; } t[] = {
        {  57, false, false, "BATT 57%",  BATTTEXT_PLAIN },
        {  21, false, false, "BATT 21%",  BATTTEXT_PLAIN },
        {  20, false, false, "BATT 20%",  BATTTEXT_LOW },      /* at 20 and under, red */
        {   0, false, false, "BATT 0%",   BATTTEXT_LOW },
        {  20, true,  false, "CHRG 20%",  BATTTEXT_CHARGE },   /* charging beats low */
        {  99, true,  false, "CHRG 99%",  BATTTEXT_CHARGE },
        { 100, true,  false, "CHARGED",   BATTTEXT_CHARGE },   /* never "CHRG 100%" */
        { 100, false, false, "CHARGED",   BATTTEXT_CHARGE },
        {  -1, false, false, "BATT",      BATTTEXT_PLAIN },    /* no reading: no number */
        {  -1, true,  false, "BATT",      BATTTEXT_PLAIN },
        {  57, false, true,  "NO BATT",   BATTTEXT_NONE },     /* USB-C, no pack */
        {  -1, true,  true,  "NO BATT",   BATTTEXT_NONE },
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) {
        char out[24];
        const batttext_kind_t k = batttext(t[i].pct, t[i].chg, t[i].ext, out, sizeof out);
        CHECK(!strcmp(out, t[i].text) && k == t[i].k, "%d%% chg %d ext %d: \"%s\" %d, not \"%s\" %d",
              t[i].pct, t[i].chg, t[i].ext, out, k, t[i].text, t[i].k);
    }
    char tiny[4];
    batttext(57, false, false, tiny, sizeof tiny);
    CHECK(!strcmp(tiny, "BAT"), "cut to the buffer: \"%s\"", tiny);
    /* 0062: through a translator, Defeatist's Japanese; the kind is the
     * same whatever the words. */
    {
        char out[48];
        CHECK(batttext_tr(57, false, false, ja, out, sizeof out) == BATTTEXT_PLAIN &&
              !strcmp(out, "電池 57%"), "\"%s\"", out);
        CHECK(batttext_tr(20, true, false, ja, out, sizeof out) == BATTTEXT_CHARGE &&
              !strcmp(out, "充電 20%"), "\"%s\"", out);
        CHECK(batttext_tr(57, false, true, ja, out, sizeof out) == BATTTEXT_NONE &&
              !strcmp(out, "電池なし"), "\"%s\"", out);
    }
    printf("batttexttest: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
