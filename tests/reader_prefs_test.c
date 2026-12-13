/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #4 — Reader typography: bounds, identifiers, and the generated sheet.
 *
 * Links the real src/reader.c. The resource stylesheet is not needed: the part
 * that carries the user's values is nion_reader_css_override(), which is pure on
 * purpose, so what is tested here is exactly what reaches WebKit.
 */

#include "reader.h"
#include "types.h"

#include <glib.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failed = 0;

static void ok(const char *label, gboolean condition)
{
    checks++;
    if (!condition) {
        failed++;
        fprintf(stderr, "MELESET %s\n", label);
    }
}

static void want_int(const char *label, gint got, gint want)
{
    checks++;
    if (got != want) {
        failed++;
        fprintf(stderr, "MELESET %s: got %d, want %d\n", label, got, want);
    }
}

static gboolean has(const char *haystack, const char *needle)
{
    return haystack && strstr(haystack, needle) != NULL;
}

static void check_override(const char *label, const NionReaderPrefs *prefs,
                           gint want_font, gint want_measure,
                           const char *want_bg, const char *unwanted_bg)
{
    gchar *css = nion_reader_css_override(prefs);
    ok(label, css != NULL);
    if (!css)
        return;

    gchar *font = g_strdup_printf("font-size: %dpx !important;", want_font);
    gchar *measure = g_strdup_printf("max-width: %dem !important;", want_measure);
    ok(label, has(css, font));
    ok(label, has(css, measure));
    ok(label, has(css, want_bg));
    if (unwanted_bg)
        ok(label, !has(css, unwanted_bg));

    /* Nothing a user or a file can supply may reach CSS syntax. The theme is an
     * enum and the numbers are bounded integers, so a stylesheet built here can
     * never contain a URL, an import, or an unescaped quote. */
    ok(label, !has(css, "url("));
    ok(label, !has(css, "@import"));
    ok(label, !has(css, "<"));
    ok(label, !has(css, "'"));

    gint open = 0, close = 0;
    for (const char *c = css; *c; c++) {
        if (*c == '{') open++;
        if (*c == '}') close++;
    }
    ok(label, open == close);

    g_free(measure);
    g_free(font);
    g_free(css);
}

int main(void)
{
    /* ---- bounds ---- */
    NionReaderPrefs p;
    nion_reader_prefs_defaults(&p);
    want_int("default font", p.font_px, NION_READER_FONT_DEFAULT_PX);
    want_int("default measure", p.measure_em, NION_READER_MEASURE_DEFAULT_EM);
    ok("default theme is light", p.theme == NION_READER_THEME_LIGHT);

    const gint bad_fonts[] = {-5, 0, 1, 13, 33, 4000};
    for (gsize i = 0; i < G_N_ELEMENTS(bad_fonts); i++) {
        NionReaderPrefs q;
        nion_reader_prefs_defaults(&q);
        q.font_px = bad_fonts[i];
        nion_reader_prefs_sanitize(&q);
        want_int("out-of-range font falls back to the default", q.font_px,
                 NION_READER_FONT_DEFAULT_PX);
    }

    const gint good_fonts[] = {14, 19, 21, 32};
    for (gsize i = 0; i < G_N_ELEMENTS(good_fonts); i++) {
        NionReaderPrefs q;
        nion_reader_prefs_defaults(&q);
        q.font_px = good_fonts[i];
        nion_reader_prefs_sanitize(&q);
        want_int("in-range font is kept", q.font_px, good_fonts[i]);
    }

    const gint bad_measures[] = {-1, 0, 25, 61, 500};
    for (gsize i = 0; i < G_N_ELEMENTS(bad_measures); i++) {
        NionReaderPrefs q;
        nion_reader_prefs_defaults(&q);
        q.measure_em = bad_measures[i];
        nion_reader_prefs_sanitize(&q);
        want_int("out-of-range measure falls back to the default", q.measure_em,
                 NION_READER_MEASURE_DEFAULT_EM);
    }

    const gint good_measures[] = {26, 38, 42, 60};
    for (gsize i = 0; i < G_N_ELEMENTS(good_measures); i++) {
        NionReaderPrefs q;
        nion_reader_prefs_defaults(&q);
        q.measure_em = good_measures[i];
        nion_reader_prefs_sanitize(&q);
        want_int("in-range measure is kept", q.measure_em, good_measures[i]);
    }

    NionReaderPrefs bad_theme;
    nion_reader_prefs_defaults(&bad_theme);
    bad_theme.theme = (NionReaderTheme)99;
    nion_reader_prefs_sanitize(&bad_theme);
    ok("unknown theme falls back to light", bad_theme.theme == NION_READER_THEME_LIGHT);

    /* ---- identifiers ---- */
    NionReaderTheme parsed = (NionReaderTheme)99;
    ok("parse light", nion_reader_theme_parse("light", &parsed) &&
                      parsed == NION_READER_THEME_LIGHT);
    ok("parse dark", nion_reader_theme_parse("dark", &parsed) &&
                     parsed == NION_READER_THEME_DARK);
    ok("parse sepia", nion_reader_theme_parse("sepia", &parsed) &&
                      parsed == NION_READER_THEME_SEPIA);
    ok("reject uppercase", !nion_reader_theme_parse("DARK", &parsed));
    ok("reject css", !nion_reader_theme_parse("dark;} body{display:none", &parsed));
    ok("reject empty", !nion_reader_theme_parse("", &parsed));
    ok("reject null", !nion_reader_theme_parse(NULL, &parsed));
    ok("parse tolerates a NULL output", nion_reader_theme_parse("sepia", NULL));
    ok("id round-trips", g_strcmp0(nion_reader_theme_id(NION_READER_THEME_DARK), "dark") == 0);

    /* ---- the generated sheet ---- */
    NionReaderPrefs defs;
    nion_reader_prefs_defaults(&defs);
    check_override("defaults", &defs, NION_READER_FONT_DEFAULT_PX,
                   NION_READER_MEASURE_DEFAULT_EM, "#fbf9f4", NULL);

    NionReaderPrefs dark = defs;
    dark.theme = NION_READER_THEME_DARK;
    check_override("dark theme", &dark, NION_READER_FONT_DEFAULT_PX,
                   NION_READER_MEASURE_DEFAULT_EM, "#17181c", "#fbf9f4");

    NionReaderPrefs sepia = defs;
    sepia.theme = NION_READER_THEME_SEPIA;
    check_override("sepia theme", &sepia, NION_READER_FONT_DEFAULT_PX,
                   NION_READER_MEASURE_DEFAULT_EM, "#f4ecd8", "#17181c");

    NionReaderPrefs bigger = defs;
    bigger.font_px = 25;
    bigger.measure_em = 46;
    check_override("custom size and measure", &bigger, 25, 46, "#fbf9f4", NULL);

    /* The same bounds apply when the stylesheet is built, not only when the value
     * is read from disk: a caller that skips sanitize cannot slip 4000px in. */
    NionReaderPrefs wild = defs;
    wild.font_px = 4000;
    wild.measure_em = 2;
    check_override("wild values are bounded before reaching CSS", &wild,
                   NION_READER_FONT_DEFAULT_PX, NION_READER_MEASURE_DEFAULT_EM,
                   "#fbf9f4", NULL);

    gchar *null_prefs = nion_reader_css_override(NULL);
    ok("NULL preferences produce the defaults", has(null_prefs, "font-size: 19px !important;"));
    g_free(null_prefs);

    /* ---- the app snapshot ---- */
    static NionApp app;
    memset(&app, 0, sizeof app);
    app.reader_font_px = 999;
    app.reader_measure_em = 0;
    app.reader_theme = (NionReaderTheme)42;
    NionReaderPrefs from_app = nion_reader_prefs_from_app(&app);
    want_int("app snapshot bounds the font", from_app.font_px, NION_READER_FONT_DEFAULT_PX);
    want_int("app snapshot bounds the measure", from_app.measure_em, NION_READER_MEASURE_DEFAULT_EM);
    ok("app snapshot bounds the theme", from_app.theme == NION_READER_THEME_LIGHT);

    app.reader_font_px = 28;
    app.reader_measure_em = 44;
    app.reader_theme = NION_READER_THEME_SEPIA;
    from_app = nion_reader_prefs_from_app(&app);
    want_int("app snapshot keeps a valid font", from_app.font_px, 28);
    want_int("app snapshot keeps a valid measure", from_app.measure_em, 44);
    ok("app snapshot keeps a valid theme", from_app.theme == NION_READER_THEME_SEPIA);

    NionReaderPrefs none = nion_reader_prefs_from_app(NULL);
    want_int("NULL app gives the default font", none.font_px, NION_READER_FONT_DEFAULT_PX);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
