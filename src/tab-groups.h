/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_TAB_GROUPS_H
#define NION_TAB_GROUPS_H

#include <glib.h>

/* v2.4.0 #6 — named sets of tabs.
 *
 * Deliberately the cheap 80% of Firefox's tab groups: a group is a name plus a
 * list of addresses. There is no tree, no colour, no drag-and-drop, and the tab
 * strip is untouched (it is a GtkNotebook; a real grouping UI would mean
 * rewriting it, which is a different change).
 *
 * The rules that matter are about what a group is *not*:
 *   - the name is display text, never a path component and never a key in the
 *     file, so a group called `../../x` cannot escape anywhere;
 *   - addresses are validated with the same predicate the address bar uses, on
 *     the way in AND on the way out, so a hand-edited file cannot make NiOn load
 *     something it would otherwise refuse;
 *   - a group that ends up with no usable address is dropped and counted rather
 *     than offered as an entry that opens nothing.
 *
 * GTK-free so all of this can be tested without a display.
 */

#define NION_TAB_GROUP_FORMAT 1
#define NION_MAX_TAB_GROUPS 32
#define NION_MAX_TAB_GROUP_URIS 64
#define NION_TAB_GROUP_NAME_MAX_CHARS 64
#define NION_MAX_TAB_GROUPS_FILE_BYTES (256 * 1024)

typedef struct {
    gchar *name;      /* display text, already cleaned */
    gchar **uris;     /* validated addresses, n_uris of them */
    guint n_uris;
} NionTabGroup;

typedef struct {
    guint groups_read;
    guint groups_skipped;  /* unreadable name, or no usable address left */
    guint uris_skipped;    /* address refused by the shared validator */
} NionTabGroupStats;

void nion_tab_group_free(NionTabGroup *group);
void nion_tab_group_stats_clear(NionTabGroupStats *stats);

/* Single line, no control characters, collapsed whitespace, at most
 * NION_TAB_GROUP_NAME_MAX_CHARS code points, trimmed. NULL when nothing usable is
 * left — an empty name is refused rather than silently replaced by a placeholder. */
gchar *nion_tab_group_clean_name(const gchar *raw);

/* Writes groups as an INI file, atomically. Returns how many groups were written;
 * an unusable name or an address the validator refuses is skipped, never written. */
guint nion_tab_groups_write(const gchar *path, const GPtrArray *groups, GError **error);

/* Reads the file into out (a GPtrArray of NionTabGroup, freed with
 * nion_tab_group_free). A missing file is not an error: it means "no groups yet".
 * Returns FALSE with error set only when the file exists and cannot be trusted. */
gboolean nion_tab_groups_read(const gchar *path, GPtrArray *out,
                              NionTabGroupStats *stats, GError **error);

#endif /* NION_TAB_GROUPS_H */
