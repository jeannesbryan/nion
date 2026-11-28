#include "tab-count-label.h"

/* One place that decides whether the word is singular. Every heading below goes
 * through it, so "1 tabs" cannot come back by someone writing a new sentence
 * next to the old ones. */
static const gchar *
tab_word(gint n)
{
    return n == 1 ? "tab" : "tabs";
}

/* The verb follows the noun it belongs to: "2 of 5 tabs match" but
 * "0 of 1 tab matches". */
static const gchar *
match_verb(gint n)
{
    return n == 1 ? "matches" : "match";
}

gchar *
nion_tab_overflow_heading(gint pages, gint shown, gboolean filtering, guint hidden)
{
    if (pages <= 0)
        return g_strdup("No open tabs");

    if (filtering) {
        /* The count describes what is on screen, not what is open: a filtered
         * list that reported the total would read as a list with missing rows. */
        return g_strdup_printf("%d of %d %s %s", shown, pages,
                               tab_word(pages), match_verb(pages));
    }

    if (hidden > 0)
        return g_strdup_printf("%d %s \u00b7 %u not visible", pages,
                               tab_word(pages), hidden);

    return g_strdup_printf("%d %s", pages, tab_word(pages));
}
