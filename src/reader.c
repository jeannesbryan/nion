/* Copyright (C) 2026 Jeannes Bryan */

/* reader (NiOn 2.2.4), typography controls added in v2.4.0 #4. */

#include "reader.h"

#include <webkit/webkit.h>

#include "types.h"

#define NION_READER_CSS_PATH "/io/github/jeannesbryan/Nion/reader.css"

typedef struct {
    const gchar *id;
    const gchar *background;
    const gchar *foreground;
    const gchar *heading;
    const gchar *link;
    const gchar *muted;
    const gchar *border;
    const gchar *code_background;
} NionReaderPalette;

/* Three fixed palettes. A theme is never taken from a string the user typed:
 * the enum is the only input, so nothing can be injected into the generated
 * stylesheet. */
static const NionReaderPalette palettes[] = {
    [NION_READER_THEME_LIGHT] = {
        "light", "#fbf9f4", "#1c1a17", "#14120f", "#8a1c1c", "#4a453d",
        "#ddd4c3", "#f0ebe0",
    },
    [NION_READER_THEME_DARK] = {
        "dark", "#17181c", "#d9d6cf", "#f1eee7", "#ff9b8a", "#a9a49b",
        "#33353c", "#22242a",
    },
    [NION_READER_THEME_SEPIA] = {
        "sepia", "#f4ecd8", "#3a3226", "#2b2418", "#8a4b16", "#5f5445",
        "#d9cbae", "#ece0c6",
    },
};

const gchar *nion_reader_css(void)
{
    static gchar *cached = NULL;
    static gboolean tried = FALSE;

    if (tried)
        return cached;
    tried = TRUE;

    GError *error = NULL;
    GBytes *bytes = g_resources_lookup_data(NION_READER_CSS_PATH,
                                           G_RESOURCE_LOOKUP_FLAGS_NONE,
                                           &error);
    if (!bytes) {
        g_warning("reader: stylesheet resource missing: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return NULL;
    }

    gsize size = 0;
    const gchar *data = g_bytes_get_data(bytes, &size);
    cached = g_strndup(data, size);
    g_bytes_unref(bytes);
    return cached;
}

const gchar *nion_reader_theme_id(NionReaderTheme theme)
{
    switch (theme) {
    case NION_READER_THEME_DARK: return palettes[NION_READER_THEME_DARK].id;
    case NION_READER_THEME_SEPIA: return palettes[NION_READER_THEME_SEPIA].id;
    case NION_READER_THEME_LIGHT:
    default: return palettes[NION_READER_THEME_LIGHT].id;
    }
}

gboolean nion_reader_theme_parse(const gchar *id, NionReaderTheme *out)
{
    if (!id || !*id)
        return FALSE;
    for (gsize i = 0; i < G_N_ELEMENTS(palettes); i++) {
        if (g_strcmp0(id, palettes[i].id) == 0) {
            if (out)
                *out = (NionReaderTheme)i;
            return TRUE;
        }
    }
    return FALSE;
}

void nion_reader_prefs_defaults(NionReaderPrefs *out)
{
    if (!out)
        return;
    out->font_px = NION_READER_FONT_DEFAULT_PX;
    out->measure_em = NION_READER_MEASURE_DEFAULT_EM;
    out->theme = NION_READER_THEME_LIGHT;
}

void nion_reader_prefs_sanitize(NionReaderPrefs *prefs)
{
    if (!prefs)
        return;
    if (prefs->font_px < NION_READER_FONT_MIN_PX ||
        prefs->font_px > NION_READER_FONT_MAX_PX)
        prefs->font_px = NION_READER_FONT_DEFAULT_PX;
    if (prefs->measure_em < NION_READER_MEASURE_MIN_EM ||
        prefs->measure_em > NION_READER_MEASURE_MAX_EM)
        prefs->measure_em = NION_READER_MEASURE_DEFAULT_EM;
    if (prefs->theme != NION_READER_THEME_LIGHT &&
        prefs->theme != NION_READER_THEME_DARK &&
        prefs->theme != NION_READER_THEME_SEPIA)
        prefs->theme = NION_READER_THEME_LIGHT;
}

NionReaderPrefs nion_reader_prefs_from_app(const NionApp *app)
{
    NionReaderPrefs prefs;
    if (!app) {
        nion_reader_prefs_defaults(&prefs);
        return prefs;
    }
    prefs.font_px = app->reader_font_px;
    prefs.measure_em = app->reader_measure_em;
    prefs.theme = app->reader_theme;
    nion_reader_prefs_sanitize(&prefs);
    return prefs;
}

gchar *nion_reader_css_override(const NionReaderPrefs *prefs)
{
    NionReaderPrefs p;
    if (prefs) {
        p = *prefs;
    } else {
        nion_reader_prefs_defaults(&p);
    }
    nion_reader_prefs_sanitize(&p);

    const NionReaderPalette *pal = &palettes[p.theme];

    /* Only integers and fixed colour literals reach this string. The size and
     * measure have already been through the bounds check, and the theme came
     * from an enum, so there is no path from a preferences file to CSS syntax. */
    gchar *override = g_strdup_printf(
        "\n/* ---- generated from Reader preferences (v2.4.0 #4) ---- */\n"
        "html { background: %s !important; }\n"
        "body {\n"
        "    background: %s !important;\n"
        "    color: %s !important;\n"
        "    font-size: %dpx !important;\n"
        "    max-width: %dem !important;\n"
        "}\n"
        "h1, h2, h3, h4, h5, h6 { color: %s !important; }\n"
        "a { color: %s !important; }\n"
        "blockquote { border-left-color: %s !important; color: %s !important; }\n"
        "pre, code { background: %s !important; }\n"
        "pre { border-color: %s !important; }\n"
        "th, td { border-color: %s !important; }\n"
        "hr { border-top-color: %s !important; }\n",
        pal->background,
        pal->background, pal->foreground, p.font_px, p.measure_em,
        pal->heading,
        pal->link,
        pal->border, pal->muted,
        pal->code_background,
        pal->border,
        pal->border,
        pal->border);
    return override;
}

gchar *nion_reader_css_with(const NionReaderPrefs *prefs)
{
    const gchar *base = nion_reader_css();
    if (!base)
        return NULL;

    gchar *override = nion_reader_css_override(prefs);
    if (!override)
        return NULL;

    gchar *combined = g_strconcat(base, override, NULL);
    g_free(override);
    return combined;
}

void nion_reader_set_enabled(NionTab *tab, gboolean enabled)
{
    if (!tab || !tab->web_view)
        return;

    /* Home, error and suspended documents are NiOn's own pages. Reader is for
     * an article the user opened, not for those placeholders. */
    if (enabled && (tab->home_page || tab->error_page || tab->discarded))
        enabled = FALSE;

    WebKitUserContentManager *manager =
        webkit_web_view_get_user_content_manager(tab->web_view);
    if (!manager)
        return;

    /* Always clear first. Adding twice would stack the sheet, and WebKit has no
     * "is this sheet attached" query, so remove_all is the only reliable reset. */
    webkit_user_content_manager_remove_all_style_sheets(manager);

    if (!enabled) {
        tab->reader_mode = FALSE;
        return;
    }

    NionReaderPrefs prefs = nion_reader_prefs_from_app(tab->app);
    gchar *css = nion_reader_css_with(&prefs);
    if (!css) {
        tab->reader_mode = FALSE;
        return;
    }

    WebKitUserStyleSheet *sheet = webkit_user_style_sheet_new(
        css,
        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_STYLE_LEVEL_USER,
        NULL,
        NULL);
    g_free(css);
    if (!sheet) {
        tab->reader_mode = FALSE;
        return;
    }

    webkit_user_content_manager_add_style_sheet(manager, sheet);
    webkit_user_style_sheet_unref(sheet);
    tab->reader_mode = TRUE;
}

void nion_reader_refresh(NionTab *tab)
{
    if (!tab || !tab->reader_mode)
        return;
    /* Same path as switching on: remove_all_style_sheets, then attach the sheet
     * built from the current preferences. A second attachment path would drift
     * from this one. */
    nion_reader_set_enabled(tab, TRUE);
}

gboolean nion_reader_toggle(NionTab *tab)
{
    if (!tab)
        return FALSE;
    nion_reader_set_enabled(tab, !tab->reader_mode);
    return tab->reader_mode;
}
