/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_IDN_BANNER_H
#define NION_IDN_BANNER_H

#include <glib.h>

#include "idn-guard.h"

/* The visible line for an international or imitating address (v2.3.14).
 *
 * Why this exists rather than a tooltip: the first version of the homograph
 * notice was a border colour plus a tooltip, and a warning that only appears
 * when the pointer rests on the address bar is a warning most people never see.
 * The border is still there, but the sentence is now on screen for as long as
 * the address is.
 *
 * The wording is built here, away from GTK, because it makes factual claims
 * about a name and those claims have to be testable headless.
 *
 * Two rules the text obeys, both asserted by tests/idn_banner_test.c:
 *   - it always names the ASCII form that will actually be resolved, so the
 *     line answers "where am I going" rather than only "this looks odd";
 *   - it never calls the site malicious. NiOn measured a string; it did not
 *     investigate the site, and saying otherwise would be a claim it cannot
 *     support.
 */

/* Returns a newly allocated single-line sentence, or NULL when there is
 * nothing worth putting on screen (a plain ASCII host). The caller owns it. */
gchar *nion_idn_banner_text(const NionIdnVerdict *verdict);

/* "suspicious" or "info" for the widget class, NULL when there is no banner.
 * Colour alone is never the signal: the difference is also in the words. */
const gchar *nion_idn_banner_style(const NionIdnVerdict *verdict);

#endif /* NION_IDN_BANNER_H */
