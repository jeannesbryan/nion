/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_SCROLL_H
#define NION_SCROLL_H

#include <glib.h>

/* v2.4.0 #2 — remember where you were in a tab.
 *
 * The session file already remembers the URI, the mute flag and the pinned flag
 * per tab; a restored tab therefore came back at the top of the page. This module
 * holds the decision, not the browser plumbing: what is worth remembering, when a
 * remembered offset may be applied, and how the request is phrased. The WebKit
 * side lives in webview.c so this stays testable without a display.
 *
 * Three rules, each of them a way the feature could otherwise lie:
 *   1. An offset belongs to one address. If the tab ends up somewhere else (a
 *      redirect, a login wall, a different page entirely), the offset is dropped
 *      rather than applied to a page it was never measured on.
 *   2. An offset is bounded. A corrupt or absurd number must not be able to ask
 *      for a position 10^9 pixels down, and a negative one is not a position.
 *   3. The page has the last word. The script clamps against the real document
 *      height, because a page that shrank since the session was saved would
 *      otherwise be scrolled to a number that does not exist.
 */

/* Deepest position worth remembering. Browsers report documents far shorter than
 * this; anything beyond it is treated as a corrupt number, not as a real page. */
#define NION_SCROLL_MAX_Y 10000000

/* How long a scrolled tab is left alone before its position is measured. A save
 * on every scroll event would rewrite session.ini dozens of times per second. */
#define NION_SCROLL_SAVE_DELAY_MS 900

/* Bounded to [0, NION_SCROLL_MAX_Y]. */
gint nion_scroll_clamp(gint y);

/* TRUE when a saved position may be applied to the page that just loaded. When it
 * returns TRUE, *out_y holds the clamped value to use. */
gboolean nion_scroll_should_restore(const gchar *saved_uri, const gchar *current_uri,
                                    gint saved_y, gint *out_y);

/* Script that scrolls to y (clamped again against the real document height) and
 * returns the position it actually reached, as a string. The only thing that ever
 * enters the script is a bounded integer, so there is no injection path. */
gchar *nion_scroll_restore_script(gint y);

/* Script that reports the current position. */
const gchar *nion_scroll_probe_script(void);

/* Parses either script's answer. Returns -1 when the answer is not a usable
 * number ("null", empty, a JSC exception string, a locale-formatted number). */
gint nion_scroll_parse_result(const gchar *text);

#endif /* NION_SCROLL_H */
