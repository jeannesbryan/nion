/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the tab overflow heading (v2.3.10).
 *
 * The bug these guard against is small and embarrassing: the menu printed
 * "1 tabs" and "0 of 1 tabs match". Wording drifts because it is written at the
 * place it is used, so the wording now lives in a GTK-free module and is
 * exercised here rather than read and hoped for.
 */

#include <glib.h>
#include <string.h>

#include "tab-count-label.h"

static gint failures = 0;
static gint checks = 0;

static void
ok(gboolean condition, const gchar *what)
{
    checks++;
    if (!condition) {
        failures++;
        g_printerr("FAIL: %s\n", what);
    }
}

static void
check_heading(gint pages, gint shown, gboolean filtering, guint hidden,
              const gchar *expected, const gchar *what)
{
    gchar *heading = nion_tab_overflow_heading(pages, shown, filtering, hidden);
    checks++;
    if (g_strcmp0(heading, expected) != 0) {
        failures++;
        g_printerr("FAIL: %s\n      expected [%s]\n      got      [%s]\n",
                   what, expected, heading ? heading : "(null)");
    }
    g_free(heading);
}

/* ---------------------------------------------------------------- *
 * One tab is never "1 tabs"
 * ---------------------------------------------------------------- */

static void
test_one_tab_is_singular(void)
{
    check_heading(1, 0, FALSE, 0, "1 tab", "a single tab is described in the singular");
    check_heading(2, 0, FALSE, 0, "2 tabs", "two tabs are described in the plural");
    check_heading(17, 0, FALSE, 0, "17 tabs", "many tabs are described in the plural");
}

static void
test_no_tabs_says_so(void)
{
    check_heading(0, 0, FALSE, 0, "No open tabs", "zero tabs says so instead of \"0 tabs\"");
    check_heading(-1, 0, FALSE, 0, "No open tabs", "a negative count is not printed");
}

/* ---------------------------------------------------------------- *
 * Filtering: the count describes the screen, and agrees with itself
 * ---------------------------------------------------------------- */

static void
test_filter_heading_singular_and_plural(void)
{
    check_heading(1, 0, TRUE, 0, "0 of 1 tab matches",
                  "one tab with nothing matching keeps the noun and verb singular");
    check_heading(1, 1, TRUE, 0, "1 of 1 tab matches",
                  "the single matching tab is pluralised correctly");
    check_heading(5, 2, TRUE, 0, "2 of 5 tabs match",
                  "five tabs with two matches read in the plural");
    check_heading(5, 0, TRUE, 0, "0 of 5 tabs match",
                  "zero matches still reports the total it filtered");
}

/* ---------------------------------------------------------------- *
 * Hidden tabs
 * ---------------------------------------------------------------- */

static void
test_hidden_tabs_heading(void)
{
    check_heading(1, 0, FALSE, 1, "1 tab \u00b7 1 not visible",
                  "the hidden count keeps the noun singular when there is one tab");
    check_heading(4, 0, FALSE, 2, "4 tabs \u00b7 2 not visible",
                  "the hidden count is described in the plural");
}

/* Filtering wins over the hidden branch: the user is looking at a filtered
 * list, so the heading has to describe the filter, not the strip. */
static void
test_filtering_wins_over_hidden(void)
{
    check_heading(4, 3, TRUE, 2, "3 of 4 tabs match",
                  "a filtered heading describes the filter, not the hidden tabs");
}

/* ---------------------------------------------------------------- *
 * Nothing invented, no crash on odd input
 * ---------------------------------------------------------------- */

static void
test_no_digits_without_a_source(void)
{
    /* Every branch must mention the number it was given, or the heading is
     * claiming a fact the caller never supplied. */
    const gint cases[][2] = { { 1, 0 }, { 3, 1 }, { 42, 7 } };
    for (gsize i = 0; i < G_N_ELEMENTS(cases); i++) {
        gchar *heading = nion_tab_overflow_heading(cases[i][0], cases[i][1], TRUE, 0);
        gchar *pages_text = g_strdup_printf("%d", cases[i][0]);
        ok(strstr(heading, pages_text) != NULL,
           "the filtered heading reports how many tabs are open");
        g_free(pages_text);
        g_free(heading);
    }
}

int
main(void)
{
    test_one_tab_is_singular();
    test_no_tabs_says_so();
    test_filter_heading_singular_and_plural();
    test_hidden_tabs_heading();
    test_filtering_wins_over_hidden();
    test_no_digits_without_a_source();

    g_print("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
