/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_LINK_PREVIEW_H
#define NION_LINK_PREVIEW_H

#include <glib.h>

/* v2.4.1: the address a link would open, shown while the pointer is over it.
 *
 * The text is a display string, not a navigation decision: NiOn's protocol and
 * local-network rules still decide what a click may load. This module only makes
 * sure the string is safe to put in a single-line label and bounded in size, so
 * a hostile link attribute cannot flood the bottom bar or smuggle a line break.
 */
#define NION_LINK_PREVIEW_MAX_CHARS 512

/* Returns newly allocated display text for a hovered link, or NULL when there is
 * nothing to show (NULL, empty or whitespace-only input). */
gchar *nion_link_preview_text(const gchar *uri);

#endif /* NION_LINK_PREVIEW_H */
