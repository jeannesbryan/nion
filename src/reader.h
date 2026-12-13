/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_READER_H
#define NION_READER_H

#include "types.h"

/* reader (NiOn 2.2.4).

   Reader mode is a WebKit user style sheet, not a page rewrite. It is attached
   to the tab's user content manager, so it survives navigation until it is
   switched off, and turning it off restores the site untouched.

   v2.4.0 #4 adds three typography controls on top of the same sheet: text size,
   column width and theme. They are generated into an override block appended to
   the resource stylesheet, and the values are bounded here rather than at the
   call sites, so a corrupt preferences file cannot produce a 2px or 900em
   column. */

#define NION_READER_FONT_MIN_PX 14
#define NION_READER_FONT_MAX_PX 32
#define NION_READER_FONT_DEFAULT_PX 19
#define NION_READER_FONT_STEP_PX 2

#define NION_READER_MEASURE_MIN_EM 26
#define NION_READER_MEASURE_MAX_EM 60
#define NION_READER_MEASURE_DEFAULT_EM 38
#define NION_READER_MEASURE_STEP_EM 4

typedef struct {
    gint font_px;
    gint measure_em;
    NionReaderTheme theme;
} NionReaderPrefs;

/* Returns the stylesheet source, or NULL if the resource is missing. */
const gchar *nion_reader_css(void);

/* Defaults, then clamp every field into its bound. Out-of-range numbers become
 * the default instead of being clamped to the nearest edge: a file edited by
 * hand with "1" almost certainly means "I do not know", not "the smallest
 * possible text". */
void nion_reader_prefs_defaults(NionReaderPrefs *out);
void nion_reader_prefs_sanitize(NionReaderPrefs *prefs);
NionReaderPrefs nion_reader_prefs_from_app(const NionApp *app);

/* The generated override block alone, built from the preferences. Pure: it
 * touches no resource, so the bounds and the generated syntax can be tested
 * without a GResource or a browser. Heap-allocated; the caller owns it. */
gchar *nion_reader_css_override(const NionReaderPrefs *prefs);

/* The resource stylesheet plus nion_reader_css_override(). Heap-allocated; the
 * caller owns it. NULL only when the resource is missing. */
gchar *nion_reader_css_with(const NionReaderPrefs *prefs);

/* Theme <-> identifier, for the preferences file and the menu. */
const gchar *nion_reader_theme_id(NionReaderTheme theme);
gboolean nion_reader_theme_parse(const gchar *id, NionReaderTheme *out);

/* Turn reader mode on or off for a tab. Safe to call with NULL. */
void nion_reader_set_enabled(NionTab *tab, gboolean enabled);

/* Re-render the sheet on a tab that already has it on (a preference changed).
 * Does nothing when reader mode is off, so a menu click cannot switch it on. */
void nion_reader_refresh(NionTab *tab);

/* Flip reader mode for the tab and return the new state. */
gboolean nion_reader_toggle(NionTab *tab);

#endif /* NION_READER_H */
