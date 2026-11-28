#include "bookmark-transfer.h"

#include "navigation.h"
#include "types.h"
#include "util.h"

#include <glib/gstdio.h>   /* GStatBuf and g_stat, for the size bound */

#include <string.h>

/* The format version this build writes and the only one it accepts. A file from a
 * future NiOn is refused rather than guessed at, because guessing is how an
 * import corrupts a list the user cannot get back. */
#define NION_BOOKMARK_EXPORT_FORMAT 1

void
nion_bookmark_entry_free(NionBookmarkEntry *entry)
{
    if (!entry)
        return;
    g_free(entry->uri);
    g_free(entry->title);
    g_free(entry);
}

void
nion_bookmark_import_stats_clear(NionBookmarkImportStats *stats)
{
    if (!stats)
        return;
    memset(stats, 0, sizeof(*stats));
}

guint
nion_bookmarks_export_file(const gchar *path, const NionBookmarkEntry *items,
                           guint count, GError **error)
{
    if (error)
        *error = NULL;
    if (!path || !*path) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "No file was chosen.");
        return 0;
    }
    if (count > 0 && !items) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The bookmark list was inconsistent.");
        return 0;
    }

    GKeyFile *key_file = g_key_file_new();
    g_key_file_set_integer(key_file, "Export", "format", NION_BOOKMARK_EXPORT_FORMAT);
    /* The count written below is the number actually written, not the number
     * offered: if an entry is skipped the header must not claim it. */
    guint written = 0;

    for (guint i = 0; i < count; i++) {
        const NionBookmarkEntry *item = &items[i];
        if (!item->uri || !*item->uri)
            continue;
        gchar *group = g_strdup_printf("Bookmark-%u", written);
        g_key_file_set_string(key_file, group, "uri", item->uri);
        g_key_file_set_string(key_file, group, "title",
                              item->title && *item->title ? item->title : item->uri);
        g_free(group);
        written++;
    }

    g_key_file_set_integer(key_file, "Export", "count", (gint)written);

    gboolean ok = nion_write_key_file_atomic(key_file, path);
    g_key_file_free(key_file);

    if (!ok) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "The file could not be written.");
        return 0;
    }
    return written;
}

gboolean
nion_bookmarks_read_file(const gchar *path, guint max_entries, GPtrArray *out,
                         NionBookmarkImportStats *stats, GError **error)
{
    if (error)
        *error = NULL;
    if (stats)
        nion_bookmark_import_stats_clear(stats);

    if (!path || !*path || !out) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "No file was chosen.");
        return FALSE;
    }

    /* Bound the read before reading: a huge file must be refused, not loaded and
     * then judged. */
    GStatBuf st;
    if (g_stat(path, &st) != 0) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_NOENT,
                            "The file could not be opened.");
        return FALSE;
    }
    if (st.st_size > NION_MAX_BOOKMARKS_FILE_BYTES) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The file is too large to be a bookmark export.");
        return FALSE;
    }

    GKeyFile *key_file = g_key_file_new();
    if (!g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, error)) {
        g_key_file_free(key_file);
        return FALSE;
    }

    GError *local = NULL;
    gint format = g_key_file_get_integer(key_file, "Export", "format", &local);
    if (local) {
        /* A bookmark storage file (bookmarks.ini) is not an export. Say so
         * instead of importing nothing and looking like a success. */
        g_clear_error(&local);
        g_key_file_free(key_file);
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "This is not a bookmark export file.");
        return FALSE;
    }
    if (format != NION_BOOKMARK_EXPORT_FORMAT) {
        g_key_file_free(key_file);
        g_set_error(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                    "This export was written by a newer NiOn (format %d).", format);
        return FALSE;
    }

    local = NULL;
    gint declared = g_key_file_get_integer(key_file, "Export", "count", &local);
    if (local || declared < 0) {
        g_clear_error(&local);
        g_key_file_free(key_file);
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The file does not say how many bookmarks it holds.");
        return FALSE;
    }

    gboolean truncated = (guint)declared > max_entries;
    guint limit = MIN((guint)declared, max_entries);

    for (guint i = 0; i < limit; i++) {
        gchar *group = g_strdup_printf("Bookmark-%u", i);
        gchar *uri = g_key_file_get_string(key_file, group, "uri", NULL);
        gchar *title = g_key_file_get_string(key_file, group, "title", NULL);
        g_free(group);

        if (!uri || !*uri) {
            if (stats)
                stats->invalid_uri++;
            g_free(uri);
            g_free(title);
            continue;
        }

        gchar *message = NULL;
        gboolean valid = strlen(uri) <= NION_MAX_SAVED_URI_BYTES &&
                         nion_validate_uri(uri, &message);
        g_free(message);

        if (!valid) {
            /* Two separate counts, because "too long" and "not a valid address"
             * are different problems and the user may want to know which. */
            if (stats) {
                if (strlen(uri) > NION_MAX_SAVED_URI_BYTES)
                    stats->oversized++;
                else
                    stats->invalid_uri++;
            }
            g_free(uri);
            g_free(title);
            continue;
        }

        NionBookmarkEntry *entry = g_new0(NionBookmarkEntry, 1);
        entry->uri = uri;
        /* Ownership, stated rather than implied: a non-empty title is taken over
         * by the entry and must not be freed here. The first version freed it
         * anyway, which left the stored title pointing at released memory and
         * turned into a double free when the entry was freed. The round-trip test
         * caught it; a passing "3 entries" count would not have. */
        if (title && *title) {
            entry->title = title;
        } else {
            entry->title = g_strdup(uri);
            g_free(title);
        }
        g_ptr_array_add(out, entry);
        if (stats)
            stats->parsed++;
    }

    /* Entries the limit pushed out are counted, not silently dropped: a file with
     * more bookmarks than the list holds must say how many were left behind. */
    if (truncated && stats) {
        stats->over_limit = (guint)declared - limit;
        stats->truncated = TRUE;
    }

    g_key_file_free(key_file);
    return TRUE;
}
