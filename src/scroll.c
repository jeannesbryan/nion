/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #2 — scroll position memory. Pure: no GTK, no WebKit, no globals. */

#include "scroll.h"

#include <string.h>

gint nion_scroll_clamp(gint y)
{
    if (y < 0)
        return 0;
    if (y > NION_SCROLL_MAX_Y)
        return NION_SCROLL_MAX_Y;
    return y;
}

gboolean nion_scroll_should_restore(const gchar *saved_uri, const gchar *current_uri,
                                    gint saved_y, gint *out_y)
{
    /* Position 0 is the default a tab starts at, so there is nothing to do. */
    if (saved_y <= 0)
        return FALSE;
    if (!saved_uri || !*saved_uri || !current_uri || !*current_uri)
        return FALSE;

    /* Exact match on purpose: session.ini stores a URI, and a tab that ends up on
     * a different address (redirect, consent page, error page) must open at the
     * top rather than at an offset measured somewhere else. */
    if (strcmp(saved_uri, current_uri) != 0)
        return FALSE;

    gint y = nion_scroll_clamp(saved_y);
    if (y <= 0)
        return FALSE;
    if (out_y)
        *out_y = y;
    return TRUE;
}

gchar *nion_scroll_restore_script(gint y)
{
    gint bounded = nion_scroll_clamp(y);
    /* documentElement is null on a page without a root element; fall back to
     * body so an odd page cannot make the script throw. The result is the
     * position actually reached, which is what gets remembered next time. */
    return g_strdup_printf(
        "(()=>{const want=%d;const d=document.documentElement;"
        "const h=(d&&d.scrollHeight)||(document.body&&document.body.scrollHeight)||0;"
        "const max=Math.max(0,h-window.innerHeight);"
        "window.scrollTo(0,Math.min(want,max));"
        "return String(Math.round(window.scrollY||0));})()",
        bounded);
}

const gchar *nion_scroll_probe_script(void)
{
    return "String(Math.round(window.scrollY||0))";
}

gint nion_scroll_parse_result(const gchar *text)
{
    if (!text)
        return -1;

    while (*text && g_ascii_isspace(*text))
        text++;
    if (!*text)
        return -1;

    /* "null" and "undefined" come back as text; both mean "no answer". */
    if (g_ascii_strncasecmp(text, "null", 4) == 0 ||
        g_ascii_strncasecmp(text, "undefined", 9) == 0)
        return -1;

    /* The answer is a number, and it starts like one. Without this, "inf" and
     * "Infinity" would be parsed as a huge value and then clamped to the maximum,
     * which is a position the page never had. */
    if (!g_ascii_isdigit(*text) && *text != '-')
        return -1;

    gchar *end = NULL;
    gdouble value = g_ascii_strtod(text, &end);
    if (end == text)
        return -1;

    /* Anything after the number must be whitespace: "12px", "12,5" and
     * "12abc" are not positions. */
    while (end && *end && g_ascii_isspace(*end))
        end++;
    if (end && *end)
        return -1;

    if (value != value) /* NaN */
        return -1;
    if (value < 0.0)
        return 0;
    if (value > (gdouble)NION_SCROLL_MAX_Y)
        return NION_SCROLL_MAX_Y;
    return (gint)(value + 0.5);
}
