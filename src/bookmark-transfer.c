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
    g_free(entry->folder);
    g_free(entry);
}

gchar *
nion_bookmark_folder_normalize(const gchar *folder)
{
    if (!folder || !*folder)
        return NULL;

    gchar *clean = g_strdup(folder);
    for (gchar *p = clean; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20 || c == 0x7f)
            *p = ' ';
    }
    g_strstrip(clean);
    if (!*clean) {
        g_free(clean);
        return NULL;
    }

    if (g_utf8_validate(clean, -1, NULL)) {
        if (g_utf8_strlen(clean, -1) > NION_MAX_BOOKMARK_FOLDER_CHARS) {
            gchar *shortened = g_utf8_substring(clean, 0, NION_MAX_BOOKMARK_FOLDER_CHARS);
            g_free(clean);
            clean = shortened;
        }
    } else if (strlen(clean) > 1024) {
        gchar *shortened = g_strndup(clean, 1024);
        g_free(clean);
        clean = shortened;
    }
    return clean;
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
        if (item->folder && *item->folder)
            g_key_file_set_string(key_file, group, "folder", item->folder);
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

/* ---- v2.4.0 #1: one validator for every format ---- */

/* Validate one entry and take ownership of uri and title (both may be NULL; the
 * callee frees them either way). Shared by the NiOn export path and the Netscape
 * path so the two cannot drift: a rule added here applies to both.
 *
 * Returns TRUE when the entry was added. Every refusal is counted, because a
 * partial import that reads like a complete one is the failure this module
 * exists to prevent. */
static gboolean
nion_bookmark_add_entry(GPtrArray *out, NionBookmarkImportStats *stats,
                        gchar *uri, gchar *title, gchar *folder)
{
    if (!uri || !*uri) {
        if (stats)
            stats->invalid_uri++;
        g_free(uri);
        g_free(title);
        g_free(folder);
        return FALSE;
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
        g_free(folder);
        return FALSE;
    }

    NionBookmarkEntry *entry = g_new0(NionBookmarkEntry, 1);
    entry->uri = uri;
    entry->folder = nion_bookmark_folder_normalize(folder);
    g_free(folder);
    /* Ownership, stated rather than implied: a non-empty title is taken over by
     * the entry and must not be freed here. The first version freed it anyway,
     * which left the stored title pointing at released memory and turned into a
     * double free when the entry was freed. The round-trip test caught it; a
     * passing "3 entries" count would not have. */
    if (title && *title) {
        if (g_utf8_validate(title, -1, NULL) &&
            g_utf8_strlen(title, -1) > NION_MAX_BOOKMARK_TITLE_CHARS) {
            entry->title = g_utf8_substring(title, 0, NION_MAX_BOOKMARK_TITLE_CHARS);
            g_free(title);
        } else if (!g_utf8_validate(title, -1, NULL) && strlen(title) > 1024) {
            entry->title = g_strndup(title, 1024);
            g_free(title);
        } else {
            entry->title = title;
        }
    } else {
        entry->title = g_strdup(uri);
        g_free(title);
    }
    g_ptr_array_add(out, entry);
    if (stats)
        stats->parsed++;
    return TRUE;
}

/* ---- v2.4.0 #1: Netscape bookmark files (Firefox, Chrome, Brave, Vivaldi) ----
 *
 * Those browsers export HTML, not NiOn's GKeyFile, so moving to NiOn used to
 * mean losing the whole list. One parser here closes all of them at once.
 *
 * Deliberately not done: reading a browser's own database (places.sqlite,
 * Bookmarks) or shelling out to a browser. Both were rejected in the roadmap —
 * they need a new dependency, sprawl over the user's files, and fail while the
 * browser is running. A file the user exports is the honest interface.
 *
 * The format is regular but is not an XML document (no namespaces, unclosed
 * tags, `<p>` all over), so this is a bounded scanner, not a general parser.
 * Folder nesting is kept on the entry, as "Folder / Subfolder". The title
 * stays the bookmark's own title.
 */

#define NION_NETSCAPE_MAX_FOLDER_DEPTH 32

static gboolean
nion_ci_prefix(const gchar *p, const gchar *end, const gchar *literal)
{
    gsize n = strlen(literal);
    if (!p || !literal || (gsize)(end - p) < n)
        return FALSE;
    return g_ascii_strncasecmp(p, literal, n) == 0;
}

static const gchar *
nion_ci_find(const gchar *start, const gchar *end, const gchar *literal)
{
    gsize n = strlen(literal);
    if (!start || !literal || n == 0 || (gsize)(end - start) < n)
        return NULL;
    for (const gchar *p = start; (gsize)(end - p) >= n; p++) {
        if (g_ascii_strncasecmp(p, literal, n) == 0)
            return p;
    }
    return NULL;
}

/* &amp; and friends must not survive into a title: "AT&amp;T" shown as
 * "AT&amp;T" is a visible bug, not a cosmetic one. Unknown entities are left
 * alone rather than replaced by a guess. */
static gchar *
nion_netscape_decode_entities(const gchar *text, gsize len)
{
    GString *out = g_string_sized_new(len + 1);
    for (gsize i = 0; i < len; i++) {
        if (text[i] != '&') {
            g_string_append_c(out, text[i]);
            continue;
        }
        /* Look for ';' within a short window; a bare '&' is just an '&'. */
        gsize limit = MIN(len, i + 12);
        gsize semi = 0;
        for (gsize j = i + 1; j < limit; j++) {
            if (text[j] == ';') {
                semi = j;
                break;
            }
            if (!g_ascii_isalnum(text[j]) && text[j] != '#')
                break;
        }
        if (!semi) {
            g_string_append_c(out, text[i]);
            continue;
        }

        gchar *entity = g_strndup(text + i + 1, semi - i - 1);
        if (g_strcmp0(entity, "amp") == 0) g_string_append_c(out, '&');
        else if (g_strcmp0(entity, "lt") == 0) g_string_append_c(out, '<');
        else if (g_strcmp0(entity, "gt") == 0) g_string_append_c(out, '>');
        else if (g_strcmp0(entity, "quot") == 0) g_string_append_c(out, '"');
        else if (g_strcmp0(entity, "apos") == 0) g_string_append_c(out, '\'');
        else if (g_strcmp0(entity, "nbsp") == 0) g_string_append_c(out, ' ');
        else if (entity[0] == '#') {
            gchar *digits = entity + 1;
            gboolean hex = (*digits == 'x' || *digits == 'X');
            if (hex)
                digits++;
            gunichar code = (gunichar)g_ascii_strtoull(digits, NULL, hex ? 16 : 10);
            if (code > 0 && code <= 0x10FFFF && g_unichar_validate(code))
                g_string_append_unichar(out, code);
            else
                g_string_append_printf(out, "&%s;", entity);
        } else {
            g_string_append_printf(out, "&%s;", entity);
        }
        g_free(entity);
        i = semi;
    }
    return g_string_free(out, FALSE);
}

/* Tag-free, entity-decoded, whitespace-collapsed text between two markers. */
static gchar *
nion_netscape_text(const gchar *start, const gchar *end)
{
    GString *plain = g_string_sized_new(64);
    for (const gchar *p = start; p < end; p++) {
        if (*p == '<') {
            const gchar *gt = memchr(p, '>', (gsize)(end - p));
            if (!gt)
                break; /* an unterminated tag swallows the rest, as in a browser */
            p = gt;
            continue;
        }
        g_string_append_c(plain, *p);
    }

    gchar *decoded = nion_netscape_decode_entities(plain->str, plain->len);
    g_string_free(plain, TRUE);

    g_strstrip(decoded);
    /* Collapse runs of whitespace: exports indent titles with newlines. */
    gchar *collapsed = g_strdup(decoded);
    gboolean space = FALSE;
    gsize w = 0;
    for (gsize r = 0; collapsed[r]; r++) {
        if (g_ascii_isspace(collapsed[r])) {
            space = TRUE;
            continue;
        }
        if (space && w > 0)
            collapsed[w++] = ' ';
        space = FALSE;
        collapsed[w++] = collapsed[r];
    }
    collapsed[w] = '\0';
    g_free(decoded);

    if (!*collapsed || !g_utf8_validate(collapsed, -1, NULL)) {
        g_free(collapsed);
        return NULL;
    }
    return collapsed;
}

/* Value of one attribute inside a tag (p points at '<', tag_end at the '>'). */
static gchar *
nion_netscape_attr(const gchar *p, const gchar *tag_end, const gchar *name)
{
    const gchar *hit = nion_ci_find(p, tag_end, name);
    if (!hit)
        return NULL;
    /* The attribute name must end at '=' (allowing spaces around it). */
    const gchar *q = hit + strlen(name);
    while (q < tag_end && g_ascii_isspace(*q))
        q++;
    if (q >= tag_end || *q != '=')
        return NULL;
    q++;
    while (q < tag_end && g_ascii_isspace(*q))
        q++;
    if (q >= tag_end)
        return NULL;

    gchar quote = 0;
    if (*q == '"' || *q == '\'')
        quote = *q++;
    const gchar *start = q;
    if (quote) {
        while (q < tag_end && *q != quote)
            q++;
        if (q >= tag_end)
            return NULL; /* unterminated quote: refuse rather than guess */
    } else {
        while (q < tag_end && !g_ascii_isspace(*q))
            q++;
    }
    if (q == start)
        return NULL;

    gchar *raw = g_strndup(start, (gsize)(q - start));
    gchar *decoded = nion_netscape_decode_entities(raw, strlen(raw));
    g_free(raw);
    return decoded;
}

/* Build "Folder / Subfolder" from the open folder frames. Empty frames add
 * nothing, so a folder with no name does not leave a stray separator. */
static gchar *
nion_netscape_folder_path(gchar **stack, guint depth)
{
    GString *out = g_string_new(NULL);
    for (guint i = 0; i < depth; i++) {
        if (!stack[i] || !*stack[i])
            continue;
        if (out->len > 0)
            g_string_append(out, " / ");
        g_string_append(out, stack[i]);
    }
    if (out->len == 0) {
        g_string_free(out, TRUE);
        return NULL;
    }
    return g_string_free(out, FALSE);
}

gboolean
nion_bookmarks_content_is_netscape(const gchar *data, gsize len)
{
    if (!data || len == 0)
        return FALSE;
    const gchar *end = data + len;
    /* Identified by content, never by file name: a .html that is really a NiOn
     * export must still take the other path, and vice versa. */
    return nion_ci_find(data, end, "<dl") != NULL &&
           nion_ci_find(data, end, "<dt") != NULL &&
           nion_ci_find(data, end, "href") != NULL;
}

gboolean
nion_bookmarks_parse_netscape(const gchar *data, gsize len, guint max_entries,
                              GPtrArray *out, NionBookmarkImportStats *stats,
                              GError **error)
{
    if (error)
        *error = NULL;
    if (!data || !out) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "No bookmark file content was read.");
        return FALSE;
    }

    /* Skip a UTF-8 BOM; some Windows exports start with one. */
    const gchar *p = data;
    const gchar *end = data + len;
    if (len >= 3 && (guchar)p[0] == 0xEF && (guchar)p[1] == 0xBB &&
        (guchar)p[2] == 0xBF)
        p += 3;

    gchar *folders[NION_NETSCAPE_MAX_FOLDER_DEPTH] = {0};
    guint depth = 0;
    gchar *pending_folder = NULL;
    guint accepted = 0;

    while (p < end) {
        const gchar *lt = memchr(p, '<', (gsize)(end - p));
        if (!lt)
            break;
        p = lt;

        if (nion_ci_prefix(p, end, "<h3")) {
            const gchar *gt = memchr(p, '>', (gsize)(end - p));
            if (!gt)
                break;
            const gchar *close = nion_ci_find(gt + 1, end, "</h3");
            g_free(pending_folder);
            pending_folder = nion_netscape_text(gt + 1, close ? close : end);
            p = close ? close + 5 : end;
            continue;
        }

        if (nion_ci_prefix(p, end, "<dl")) {
            if (depth < NION_NETSCAPE_MAX_FOLDER_DEPTH) {
                folders[depth++] = pending_folder; /* ownership moves to the frame */
                pending_folder = NULL;
            } else {
                /* Too deep: keep the bookmarks, drop the name. Refusing the whole
                 * file over a decorative prefix would lose real entries. */
                g_clear_pointer(&pending_folder, g_free);
            }
            const gchar *gt = memchr(p, '>', (gsize)(end - p));
            p = gt ? gt + 1 : end;
            continue;
        }

        if (nion_ci_prefix(p, end, "</dl")) {
            if (depth > 0) {
                depth--;
                g_free(folders[depth]);
                folders[depth] = NULL;
            }
            const gchar *gt = memchr(p, '>', (gsize)(end - p));
            p = gt ? gt + 1 : end;
            continue;
        }

        /* "<a" must be a tag, not the beginning of "<abbr>". */
        gboolean is_anchor = nion_ci_prefix(p, end, "<a") &&
                             ((gsize)(end - p) > 2) &&
                             (g_ascii_isspace(p[2]) || p[2] == '>');
        if (is_anchor) {
            const gchar *gt = memchr(p, '>', (gsize)(end - p));
            if (!gt)
                break;
            gchar *uri = nion_netscape_attr(p, gt, "href");
            const gchar *close = nion_ci_find(gt + 1, end, "</a");
            gchar *title = nion_netscape_text(gt + 1, close ? close : end);
            p = close ? close + 4 : end;

            gchar *folder = nion_netscape_folder_path(folders, depth);

            if (accepted >= max_entries) {
                /* Counted, not swallowed: the report says how many were left. */
                if (stats) {
                    stats->over_limit++;
                    stats->truncated = TRUE;
                }
                g_free(uri);
                g_free(title);
                g_free(folder);
                continue;
            }
            if (nion_bookmark_add_entry(out, stats, uri, title, folder))
                accepted++;
            continue;
        }

        p++;
    }

    g_free(pending_folder);
    for (guint i = 0; i < depth; i++)
        g_free(folders[i]);

    return TRUE;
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

    gchar *data = NULL;
    gsize data_len = 0;
    if (!g_file_get_contents(path, &data, &data_len, error))
        return FALSE;

    /* v2.4.0 #1: Firefox, Chrome, Brave and Vivaldi write Netscape HTML. The
     * format is decided by what is in the file, not by its extension. */
    if (nion_bookmarks_content_is_netscape(data, data_len)) {
        gboolean parsed = nion_bookmarks_parse_netscape(data, data_len, max_entries,
                                                        out, stats, error);
        g_free(data);
        return parsed;
    }

    GKeyFile *key_file = g_key_file_new();
    gboolean loaded = g_key_file_load_from_data(key_file, data, data_len,
                                                G_KEY_FILE_NONE, error);
    g_free(data);
    if (!loaded) {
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
        gchar *folder = g_key_file_get_string(key_file, group, "folder", NULL);
        g_free(group);

        /* One validator for every format, so a rule added for the export path
         * applies to a Firefox import too. */
        nion_bookmark_add_entry(out, stats, uri, title, folder);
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
