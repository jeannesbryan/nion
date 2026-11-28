/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for bookmark export and import (v2.3.13).
 *
 * An import file is untrusted input that can rewrite a list the user cannot get
 * back, so most of these tests are about refusal and about counting honestly:
 *   - a file from a newer NiOn is refused, not guessed at;
 *   - a bookmark storage file (bookmarks.ini) is refused as "not an export";
 *   - an oversized file is refused before it is parsed;
 *   - invalid addresses are skipped AND counted;
 *   - entries beyond the limit are counted as left out, not silently dropped.
 *
 * The failure mode being guarded against is a partial import that reports success
 * and looks complete.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "bookmark-transfer.h"
#include "types.h"

static gint failures = 0;
static gint checks = 0;

static void
ok(gboolean condition, const char *fmt, ...)
{
    checks++;
    if (!condition) {
        failures++;
        va_list args;
        va_start(args, fmt);
        g_printerr("FAIL: ");
        g_vfprintf(stderr, fmt, args);
        g_printerr("\n");
        va_end(args);
    }
}

static gchar *
temp_file_with(const gchar *contents)
{
    GError *error = NULL;
    gchar *path = NULL;
    gint fd = g_file_open_tmp("nion-bmtest-XXXXXX.ini", &path, &error);
    if (fd < 0) {
        g_clear_error(&error);
        return NULL;
    }
    close(fd);
    if (!g_file_set_contents(path, contents, -1, &error)) {
        g_clear_error(&error);
        g_free(path);
        return NULL;
    }
    return path;
}

static GPtrArray *
entries(void)
{
    return g_ptr_array_new_with_free_func((GDestroyNotify)nion_bookmark_entry_free);
}

/* ---------------------------------------------------------------- *
 * Export
 * ---------------------------------------------------------------- */

static void
test_export_then_import_round_trip(void)
{
    NionBookmarkEntry items[3] = {
        { (gchar *)"https://example.com/", (gchar *)"Example" },
        { (gchar *)"https://jeannesbryan.my.id/", (gchar *)"Jeannes Bryan" },
        { (gchar *)"http://example.org/page", (gchar *)"A page" },
    };

    gchar *path = temp_file_with("");
    GError *error = NULL;
    guint written = nion_bookmarks_export_file(path, items, 3, &error);
    ok(written == 3, "all three entries are written (wrote %u, %s)", written,
       error ? error->message : "no error");
    g_clear_error(&error);

    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(read, "the file it just wrote is readable (%s)",
       error ? error->message : "no error");
    ok(out->len == 3, "all three entries come back (got %u)", out->len);
    ok(stats.parsed == 3, "the stats count three parsed entries");
    ok(stats.invalid_uri == 0, "a clean round trip reports no invalid entries");

    if (out->len == 3) {
        NionBookmarkEntry *first = g_ptr_array_index(out, 0);
        ok(g_strcmp0(first->uri, "https://example.com/") == 0,
           "the address survives the round trip");
        ok(g_strcmp0(first->title, "Example") == 0,
           "the title survives the round trip");
    }

    g_ptr_array_free(out, TRUE);
    g_clear_error(&error);
    g_unlink(path);
    g_free(path);
}

static void
test_export_skips_empty_uri_and_counts_only_written(void)
{
    NionBookmarkEntry items[3] = {
        { (gchar *)"https://example.com/", (gchar *)"Example" },
        { (gchar *)"", (gchar *)"No address" },
        { (gchar *)"https://example.net/", (gchar *)"Second" },
    };

    gchar *path = temp_file_with("");
    GError *error = NULL;
    guint written = nion_bookmarks_export_file(path, items, 3, &error);
    ok(written == 2, "an entry with no address is not written (wrote %u)", written);

    /* The header count must agree with what is actually in the file, or a reader
     * would look for an entry that was never written. */
    GKeyFile *kf = g_key_file_new();
    g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL);
    gint declared = g_key_file_get_integer(kf, "Export", "count", NULL);
    ok(declared == 2, "the file declares the number actually written (declared %d)",
       declared);
    g_key_file_free(kf);

    g_clear_error(&error);
    g_unlink(path);
    g_free(path);
}

/* ---------------------------------------------------------------- *
 * Refusal: files that must not be trusted
 * ---------------------------------------------------------------- */

static void
test_refuses_newer_format(void)
{
    gchar *path = temp_file_with(
        "[Export]\nformat=99\ncount=1\n\n[Bookmark-0]\nuri=https://example.com/\n");
    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;

    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(!read, "a file from a newer NiOn is refused instead of guessed at");
    ok(error != NULL, "the refusal comes with a reason the user can read");
    ok(out->len == 0, "nothing is added when the file is refused");

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

static void
test_refuses_a_bookmark_storage_file(void)
{
    /* bookmarks.ini is what NiOn itself writes for storage. Importing it would
     * appear to work and add nothing, which is worse than a clear refusal. */
    gchar *path = temp_file_with(
        "[Bookmarks]\ncount=1\n\n[Bookmark-0]\nuri=https://example.com/\ntitle=Example\n");
    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;

    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(!read, "a storage file is refused as not being an export");
    ok(error && strstr(error->message, "not a bookmark export") != NULL,
       "the reason says it is not an export: %s", error ? error->message : "(none)");
    ok(out->len == 0, "nothing is added from a storage file");

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

static void
test_refuses_missing_file(void)
{
    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;
    gboolean read = nion_bookmarks_read_file("/nonexistent/dir/nope.ini", 10, out,
                                             &stats, &error);
    ok(!read, "a file that does not exist is refused, not treated as empty");
    ok(error != NULL, "the refusal explains itself");
    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
}

static void
test_refuses_oversized_file(void)
{
    /* Just past the bound. The point is that it is refused on size, before any
     * parsing happens. */
    gsize size = NION_MAX_BOOKMARKS_FILE_BYTES + 1024;
    gchar *blob = g_malloc0(size + 1);
    memset(blob, 'x', size);
    blob[size] = '\0';
    gchar *path = temp_file_with(blob);
    g_free(blob);

    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;
    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(!read, "a file larger than any bookmark export is refused");
    ok(error && strstr(error->message, "too large") != NULL,
       "the reason says the file is too large: %s", error ? error->message : "(none)");

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

/* ---------------------------------------------------------------- *
 * Honest counting
 * ---------------------------------------------------------------- */

static void
test_invalid_addresses_are_skipped_and_counted(void)
{
    gchar *path = temp_file_with(
        "[Export]\nformat=1\ncount=3\n\n"
        "[Bookmark-0]\nuri=https://example.com/\ntitle=Good\n\n"
        "[Bookmark-1]\nuri=javascript:alert(1)\ntitle=Script\n\n"
        "[Bookmark-2]\nuri=example\n\n");
    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;

    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(read, "a file with some bad addresses is still readable (%s)",
       error ? error->message : "no error");
    ok(stats.parsed == 1, "only the valid address is accepted (parsed %u)", stats.parsed);
    ok(stats.invalid_uri == 2, "both rejected addresses are counted (counted %u)",
       stats.invalid_uri);
    ok(out->len == 1, "the rejected addresses do not reach the caller (got %u)",
       out->len);

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

static void
test_entries_beyond_the_limit_are_counted_not_dropped(void)
{
    GString *body = g_string_new("[Export]\nformat=1\ncount=5\n\n");
    for (gint i = 0; i < 5; i++)
        g_string_append_printf(body, "[Bookmark-%d]\nuri=https://example.com/%d\n\n",
                               i, i);
    gchar *path = temp_file_with(body->str);
    g_string_free(body, TRUE);

    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;

    gboolean read = nion_bookmarks_read_file(path, 2, out, &stats, &error);
    ok(read, "a file with more entries than the limit is readable");
    ok(out->len == 2, "only the accepted number of entries is returned (got %u)",
       out->len);
    ok(stats.over_limit == 3, "the entries left behind are counted (counted %u)",
       stats.over_limit);
    ok(stats.truncated, "the result says it was truncated instead of looking complete");

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

static void
test_empty_export_is_readable_and_says_nothing(void)
{
    gchar *path = temp_file_with("[Export]\nformat=1\ncount=0\n");
    GPtrArray *out = entries();
    NionBookmarkImportStats stats;
    GError *error = NULL;

    gboolean read = nion_bookmarks_read_file(path, 10, out, &stats, &error);
    ok(read, "an empty export is valid, not an error");
    ok(out->len == 0 && stats.parsed == 0, "an empty export yields nothing");
    ok(stats.invalid_uri == 0 && stats.over_limit == 0,
       "an empty export is not reported as having skipped anything");

    g_clear_error(&error);
    g_ptr_array_free(out, TRUE);
    g_unlink(path);
    g_free(path);
}

static void
test_importing_twice_adds_nothing_extra(void)
{
    /* Dedup lives in bookmarks.c, but the file side must at least be stable: the
     * same file parsed twice yields the same entries, so the caller's duplicate
     * check is what decides. This documents that division. */
    gchar *path = temp_file_with(
        "[Export]\nformat=1\ncount=1\n\n[Bookmark-0]\nuri=https://example.com/\n");

    GPtrArray *first = entries();
    GPtrArray *second = entries();
    NionBookmarkImportStats st1, st2;
    GError *error = NULL;

    ok(nion_bookmarks_read_file(path, 10, first, &st1, &error), "first read works");
    ok(nion_bookmarks_read_file(path, 10, second, &st2, &error), "second read works");
    ok(st1.parsed == 1 && st2.parsed == 1,
       "the same file produces the same count both times");

    g_clear_error(&error);
    g_ptr_array_free(first, TRUE);
    g_ptr_array_free(second, TRUE);
    g_unlink(path);
    g_free(path);
}

int
main(void)
{
    test_export_then_import_round_trip();
    test_export_skips_empty_uri_and_counts_only_written();
    test_refuses_newer_format();
    test_refuses_a_bookmark_storage_file();
    test_refuses_missing_file();
    test_refuses_oversized_file();
    test_invalid_addresses_are_skipped_and_counted();
    test_entries_beyond_the_limit_are_counted_not_dropped();
    test_empty_export_is_readable_and_says_nothing();
    test_importing_twice_adds_nothing_extra();

    g_print("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
