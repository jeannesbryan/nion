#ifndef NION_TAB_COUNT_LABEL_H
#define NION_TAB_COUNT_LABEL_H

#include <glib.h>

/* Heading for the tab overflow menu, for example "5 tabs" or "2 of 5 tabs match".
 *
 * Kept free of GTK on purpose, for the same reason as find-label.c: the wording
 * is the part most likely to drift, and a heading is easier to exercise by a
 * harness that links this file than by reading the code and hoping. It also
 * removes the temptation to build the sentence at the call site, which is how
 * the menu ended up printing "1 tabs".
 *
 * pages is the number of open tabs. shown is only meaningful when filtering is
 * TRUE: it counts the tabs the filter kept, which can be zero while pages is
 * one. hidden is the number of open tabs the strip has no room for.
 *
 * Returns a newly allocated string. Caller owns the result.
 */
gchar *nion_tab_overflow_heading(gint pages, gint shown, gboolean filtering, guint hidden);

#endif
