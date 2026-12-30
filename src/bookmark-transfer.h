#ifndef NION_BOOKMARK_TRANSFER_H
#define NION_BOOKMARK_TRANSFER_H

#include <glib.h>

/* Bookmark export and import (v2.3.13).
 *
 * README says NiOn has no sync, no account, no cloud, and that stays true. A
 * single file the user moves themselves is a different thing: it lets a
 * bookmarks list survive a reinstall, move to another machine, or be inspected
 * before being trusted. Nothing here touches the network.
 *
 * Two rules, both inherited from how this repo already treats files that come
 * from outside (bridges.ini, session.ini):
 *   1. An import file is untrusted input. Its declared format version must be one
 *      this build understands, its size is bounded, every URI is validated with
 *      the same predicate the address bar uses, and a file that fails outright is
 *      refused rather than half-read.
 *   2. What was skipped is reported, never swallowed. A file with 50 entries of
 *      which 3 were malformed must say "47 added, 3 skipped", because a silent
 *      partial import looks exactly like a complete one.
 *
 * GTK-free so the parsing and validation can be exercised without a display.
 */

typedef struct {
    gchar *uri;
    gchar *title;
    gchar *folder;
} NionBookmarkEntry;

/* Returns a newly allocated folder path, or NULL when the input is empty.
 * Control characters become spaces and the result is bounded. The folder is
 * display text only. */
gchar *nion_bookmark_folder_normalize(const gchar *folder);

/* What happened to the entries in a file. Every field is a count the caller can
 * show to the user; none of them is an estimate. */
typedef struct {
    guint parsed;        /* entries that were read and are valid */
    guint invalid_uri;   /* skipped: the URI failed validation */
    guint oversized;     /* skipped: the URI was longer than NION_MAX_SAVED_URI_BYTES */
    guint over_limit;    /* skipped: the import limit was already reached */
    gboolean truncated;  /* the file claimed more entries than the limit allows */
} NionBookmarkImportStats;

void nion_bookmark_import_stats_clear(NionBookmarkImportStats *stats);
void nion_bookmark_entry_free(NionBookmarkEntry *entry);

/* Writes count entries to path as a GKeyFile. Returns the number written, or 0
 * on failure with error set. Writing is atomic: a partial file is never left
 * behind on a full disk. */
guint nion_bookmarks_export_file(const gchar *path, const NionBookmarkEntry *items,
                                 guint count, GError **error);

/* Reads path into out (a GPtrArray of NionBookmarkEntry, freed with
 * nion_bookmark_entry_free). Returns TRUE when the file was understood, even if
 * some entries were skipped; stats says how many and why. Returns FALSE with
 * error set when the file cannot be trusted at all, in which case out is
 * untouched.
 *
 * max_entries bounds how many are accepted, so a huge file cannot exhaust memory
 * before the caller gets a chance to refuse it. */
gboolean nion_bookmarks_read_file(const gchar *path, guint max_entries,
                                  GPtrArray *out, NionBookmarkImportStats *stats,
                                  GError **error);

/* ---- v2.4.0 #1: Netscape bookmark files (Firefox / Chrome / Brave / Vivaldi) ----
 *
 * Those browsers export HTML. nion_bookmarks_read_file() detects that format by
 * content and routes here, so callers do not need to know which browser produced
 * the file. Both functions are exposed for the test harness: they take memory,
 * not a path, so a fixture can exercise them without a temporary file.
 *
 * Folder nesting is kept as the entry's folder path ("Folder / Subfolder").
 * The title stays the bookmark's own title.
 */

/* TRUE when the content looks like a Netscape bookmark file. Content, never the
 * file name: a mislabelled export must still take the right path. */
gboolean nion_bookmarks_content_is_netscape(const gchar *data, gsize len);

/* Parses data into out (entries freed with nion_bookmark_entry_free). Bounds are
 * enforced here: max_entries caps how many are accepted, and the same URI and
 * title limits as the NiOn export path apply. Entries left out by the cap are
 * counted in stats->over_limit with stats->truncated set. */
gboolean nion_bookmarks_parse_netscape(const gchar *data, gsize len, guint max_entries,
                                       GPtrArray *out, NionBookmarkImportStats *stats,
                                       GError **error);

#endif
