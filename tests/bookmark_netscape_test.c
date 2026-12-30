/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #1 — importing Firefox / Chrome bookmark files.
 *
 * Links the real src/bookmark-transfer.c and runs it over real exports
 * (tests/fixtures/bookmarks/README.md says where each file came from). The
 * expectations below are read off the fixture content, not off the parser: the
 * number of `<DT><A HREF` lines in each file is the count asserted.
 *
 * argv[1] is the fixture directory.
 */

#include "bookmark-transfer.h"
#include "types.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failed = 0;

static void ok(const char *label, gboolean condition)
{
    checks++;
    if (!condition) {
        failed++;
        fprintf(stderr, "MELESET %s\n", label);
    }
}

static void want_uint(const char *label, guint got, guint want)
{
    checks++;
    if (got != want) {
        failed++;
        fprintf(stderr, "MELESET %s: got %u, want %u\n", label, got, want);
    }
}

static gchar *
fixture(const gchar *dir, const gchar *name)
{
    return g_build_filename(dir, name, NULL);
}

static gchar *
slurp(const gchar *path, gsize *len)
{
    gchar *data = NULL;
    if (!g_file_get_contents(path, &data, len, NULL))
        return NULL;
    return data;
}

static const NionBookmarkEntry *
entry_at(GPtrArray *entries, guint i)
{
    return i < entries->len ? g_ptr_array_index(entries, i) : NULL;
}

/* Parses a fixture through the public entry point and returns the entries. */
static GPtrArray *
parse_fixture(const char *dir, const char *name, guint max_entries,
              NionBookmarkImportStats *stats, gboolean *understood)
{
    gchar *path = fixture(dir, name);
    gsize len = 0;
    gchar *data = slurp(path, &len);
    g_free(path);

    GPtrArray *entries = g_ptr_array_new_with_free_func(
        (GDestroyNotify)nion_bookmark_entry_free);
    *understood = FALSE;
    if (!data)
        return entries;

    ok(name, nion_bookmarks_content_is_netscape(data, len));
    *understood = nion_bookmarks_parse_netscape(data, len, max_entries, entries,
                                               stats, NULL);
    g_free(data);
    return entries;
}

static gboolean
has_entry(GPtrArray *entries, const char *uri, const char *title)
{
    for (guint i = 0; i < entries->len; i++) {
        const NionBookmarkEntry *e = g_ptr_array_index(entries, i);
        if (g_strcmp0(e->uri, uri) == 0 && g_strcmp0(e->title, title) == 0)
            return TRUE;
    }
    return FALSE;
}

static gboolean
has_filed(GPtrArray *entries, const char *uri, const char *title, const char *folder)
{
    for (guint i = 0; i < entries->len; i++) {
        const NionBookmarkEntry *e = g_ptr_array_index(entries, i);
        if (g_strcmp0(e->uri, uri) == 0 &&
            g_strcmp0(e->title, title) == 0 &&
            g_strcmp0(e->folder, folder) == 0)
            return TRUE;
    }
    return FALSE;
}

static const NionBookmarkEntry *
find_partial_uri(GPtrArray *entries, const char *needle)
{
    for (guint i = 0; i < entries->len; i++) {
        const NionBookmarkEntry *e = g_ptr_array_index(entries, i);
        if (e->uri && strstr(e->uri, needle))
            return e;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixture-dir>\n", argv[0]);
        return 2;
    }
    const char *dir = argv[1];
    NionBookmarkImportStats stats;
    gboolean understood = FALSE;

    /* ---- a real Firefox profile file ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *ff = parse_fixture(dir, "firefox-profile.html", 5000, &stats, &understood);
    ok("firefox fixture is understood", understood);
    want_uint("firefox entry count", ff->len, 10);
    want_uint("firefox parsed count", stats.parsed, 10);
    want_uint("firefox nothing skipped", stats.invalid_uri + stats.oversized, 0);
    ok("firefox keeps the toolbar folder separate from the title",
       has_filed(ff, "https://www.mozilla.org/en-US/firefox/central/",
                 "Getting Started", "Bookmarks Toolbar Folder"));
    ok("firefox keeps a nested folder name",
       has_filed(ff, "https://selks/rules/",
                 "Scirius ruleset management",
                 "S E L K S - scirius and dashboards"));
    ok("firefox reads a URI with a non-default port",
       has_filed(ff, "https://selks/app/kibana#/dashboard/ALL",
                 "IDS-ALL-Events",
                 "S E L K S - scirius and dashboards"));
    ok("firefox reads the last entry of a folder",
       has_filed(ff, "https://github.com/StamusNetworks/SELKS/wiki",
                 "SELKS wiki", "S E L K S Help and Info"));
    g_ptr_array_free(ff, TRUE);

    /* ---- a real Safari export ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *safari = parse_fixture(dir, "safari-export.html", 5000, &stats, &understood);
    ok("safari fixture is understood", understood);
    want_uint("safari entry count", safari->len, 6);
    ok("safari reads an H3 with a value-less attribute",
       has_filed(safari, "https://www.apple.com/", "Apple", "Favorites"));
    ok("safari follows two levels of folders",
       has_filed(safari, "https://example.net/", "Example Net", "Favorites / Reading"));
    ok("safari reads a folder whose empty name adds no prefix",
       has_filed(safari, "https://trains.example.com/", "Trains", "Travel"));
    ok("safari reads a folder with a dotted attribute",
       has_filed(safari, "https://later.example.com/", "Read later", "Reading List"));
    g_ptr_array_free(safari, TRUE);

    /* ---- a real Chrome export ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *chrome = parse_fixture(dir, "chrome-google-export.html", 5000,
                                      &stats, &understood);
    ok("chrome fixture is understood", understood);
    want_uint("chrome entry count", chrome->len, 7);
    ok("chrome reads a non-ASCII title",
       has_filed(chrome, "http://maps.google.com/?cid=7106818742471532436",
                 "สุสานเซี่ยงเข่ง", "Unlabeled"));

    const NionBookmarkEntry *amp = find_partial_uri(chrome, "ftid=");
    ok("chrome entry with an entity in the URI exists", amp != NULL);
    if (amp) {
        ok("&amp; in an HREF is decoded", !strstr(amp->uri, "&amp;"));
        ok("the decoded & survives", strstr(amp->uri, "&ftid=") != NULL);
        /* Percent-encoded UTF-8 must be left alone: decoding it would change the
         * address the browser opens. */
        ok("percent escapes are not decoded", strstr(amp->uri, "%E0%B8%9E") != NULL);
    }
    g_ptr_array_free(chrome, TRUE);

    /* ---- entities in a title ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *ent = parse_fixture(dir, "derived/chrome-entities.html", 5000,
                                   &stats, &understood);
    ok("entities fixture is understood", understood);
    want_uint("entities entry count", ent->len, 7);
    ok("named entity decoded in a title",
       has_filed(ent, "http://maps.google.com/?cid=693167819525822122",
                 "AT&T & friends", "Unlabeled"));
    ok("numeric entity and &quot; decoded in a title",
       has_filed(ent, "http://maps.google.com/?cid=14718363184140648707",
                 "Café \"quoted\"", "Unlabeled"));
    g_ptr_array_free(ent, TRUE);

    /* ---- the folder-depth bound ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *deep = parse_fixture(dir, "derived/safari-40-folders.html", 5000,
                                    &stats, &understood);
    ok("deep fixture is understood", understood);
    want_uint("deep nesting loses no entries", deep->len, 6);
    const NionBookmarkEntry *apple = NULL;
    for (guint i = 0; i < deep->len; i++) {
        const NionBookmarkEntry *e = entry_at(deep, i);
        if (e && g_strcmp0(e->uri, "https://www.apple.com/") == 0)
            apple = e;
    }
    ok("deep fixture still contains the entry", apple != NULL);
    if (apple) {
        guint separators = 0;
        for (const char *c = apple->folder; c && (c = strstr(c, " / ")); c += 3)
            separators++;
        /* 40 real folders, the bound is 32: the path stops growing and the
         * bookmark is kept rather than the whole file being refused. */
        want_uint("folder path stops at the bound", separators, 31);
        ok("deep title stays the bookmark name",
           g_strcmp0(apple->title, "Apple") == 0);
    }
    g_ptr_array_free(deep, TRUE);

    /* ---- the title bound, reached through deep long folder names ---- */
    {
        gchar *path = fixture(dir, "safari-export.html");
        gsize len = 0;
        gchar *data = slurp(path, &len);
        g_free(path);
        ok("title-bound fixture has content", data != NULL);
        if (data) {
            GString *longer = g_string_new(NULL);
            for (int i = 0; i < 40; i++)
                g_string_append(longer, "\t\t<DT><H3 FOLDED>abcdefghij</H3>\n\t\t<DL><p>\n");
            const char *needle = "\t\t<DT><A HREF=\"https://www.apple.com/\">Apple</A>\n";
            const char *hit = strstr(data, needle);
            ok("title-bound anchor found", hit != NULL);
            if (hit) {
                g_string_append_len(longer, data, (gssize)(hit - data));
                g_string_append(longer, needle);
                for (int i = 0; i < 40; i++)
                    g_string_append(longer, "\t\t</DL><p>\n");
                g_string_append(longer, hit + strlen(needle));

                GPtrArray *out = g_ptr_array_new_with_free_func(
                    (GDestroyNotify)nion_bookmark_entry_free);
                NionBookmarkImportStats ts;
                nion_bookmark_import_stats_clear(&ts);
                ok("long-folder file parses",
                   nion_bookmarks_parse_netscape(longer->str, longer->len, 5000,
                                                out, &ts, NULL));
                const NionBookmarkEntry *apple2 = NULL;
                for (guint i = 0; i < out->len; i++) {
                    const NionBookmarkEntry *e = g_ptr_array_index(out, i);
                    if (e && g_strcmp0(e->uri, "https://www.apple.com/") == 0)
                        apple2 = e;
                }
                ok("long-folder entry kept", apple2 != NULL);
                if (apple2) {
                    ok("long-folder title stays the bookmark name",
                       g_strcmp0(apple2->title, "Apple") == 0);
                    want_uint("folder is cut at the documented limit",
                              apple2->folder
                                  ? (guint)g_utf8_strlen(apple2->folder, -1)
                                  : 0,
                              NION_MAX_BOOKMARK_FOLDER_CHARS);
                }
                g_ptr_array_free(out, TRUE);
            }
            g_string_free(longer, TRUE);
        }
        g_free(data);
    }

    /* ---- the entry cap ---- */
    nion_bookmark_import_stats_clear(&stats);
    GPtrArray *capped = parse_fixture(dir, "chrome-google-export.html", 3,
                                      &stats, &understood);
    ok("capped parse is understood", understood);
    want_uint("cap accepts only max_entries", capped->len, 3);
    want_uint("cap counts what it left out", stats.over_limit, 4);
    ok("cap reports truncation", stats.truncated);
    g_ptr_array_free(capped, TRUE);

    /* ---- a URI the address bar would refuse ---- */
    {
        gchar *path = fixture(dir, "chrome-google-export.html");
        gsize len = 0;
        gchar *data = slurp(path, &len);
        g_free(path);
        ok("hostile rewrite has content", data != NULL);
        if (data) {
            gchar *hostile = g_strdup(data);
            /* The quoted value, so the attribute parser sees a complete tag. The
             * replacement is built to the exact same length: the first version of
             * this test copied strlen(anchor) bytes from a shorter literal, which
             * read past its end, wrote garbage into the tag and made the failure
             * look like a parser bug. */
            const char *anchor = "\"http://maps.google.com/?cid=7106818742471532436\"";
            gchar *at = strstr(hostile, anchor);
            ok("hostile rewrite found its anchor", at != NULL);
            if (at) {
                const char *js = "javascript:alert(1)";
                gchar *replacement = g_strdup_printf("\"%s%*s\"", js,
                    (int)(strlen(anchor) - 2 - strlen(js)), "");
                ok("replacement has the same length", strlen(replacement) == strlen(anchor));
                memcpy(at, replacement, strlen(anchor));
                g_free(replacement);
                GPtrArray *out = g_ptr_array_new_with_free_func(
                    (GDestroyNotify)nion_bookmark_entry_free);
                NionBookmarkImportStats hs;
                nion_bookmark_import_stats_clear(&hs);
                ok("hostile file still parses",
                   nion_bookmarks_parse_netscape(hostile, strlen(hostile), 5000,
                                                out, &hs, NULL));
                want_uint("script URI refused", hs.invalid_uri, 1);
                want_uint("the other six still imported", out->len, 6);
                g_ptr_array_free(out, TRUE);
            }
            g_free(hostile);
        }
        g_free(data);
    }

    /* ---- detection is by content, and the NiOn export still works ---- */
    {
        gchar *tmpdir = g_dir_make_tmp("nion-bmfix-XXXXXX", NULL);
        ok("temp dir created", tmpdir != NULL);
        if (!tmpdir)
            return 1;

        /* An empty file: not a bookmark file in either format. */
        gchar *empty = g_build_filename(tmpdir, "empty.html", NULL);
        g_file_set_contents(empty, "", 0, NULL);
        GPtrArray *out = g_ptr_array_new_with_free_func(
            (GDestroyNotify)nion_bookmark_entry_free);
        NionBookmarkImportStats es;
        nion_bookmark_import_stats_clear(&es);
        ok("empty file is refused", !nion_bookmarks_read_file(empty, 5000, out, &es, NULL));
        g_free(empty);

        /* Plain text that is not a bookmark file. */
        gchar *text = g_build_filename(tmpdir, "notes.html", NULL);
        g_file_set_contents(text, "<html><body>hello</body></html>", -1, NULL);
        ok("a page that is not a bookmark file is refused",
           !nion_bookmarks_read_file(text, 5000, out, &es, NULL));
        g_free(text);
        g_ptr_array_free(out, TRUE);

        /* A NiOn export written by the real exporter, saved with an .html name:
         * the extension must not send it down the Netscape path. */
        NionBookmarkEntry items[2] = {
            { .uri = (gchar *)"https://example.org/a", .title = (gchar *)"A & B" },
            { .uri = (gchar *)"https://example.org/b", .title = (gchar *)"Second" },
        };
        gchar *v1 = g_build_filename(tmpdir, "nion-export.html", NULL);
        GError *error = NULL;
        guint written = nion_bookmarks_export_file(v1, items, 2, &error);
        ok("NiOn export written", written == 2 && error == NULL);
        g_clear_error(&error);

        gsize v1_len = 0;
        gchar *v1_data = slurp(v1, &v1_len);
        ok("a NiOn export is not detected as Netscape",
           v1_data && !nion_bookmarks_content_is_netscape(v1_data, v1_len));
        g_free(v1_data);

        GPtrArray *round = g_ptr_array_new_with_free_func(
            (GDestroyNotify)nion_bookmark_entry_free);
        NionBookmarkImportStats rs;
        nion_bookmark_import_stats_clear(&rs);
        ok("a NiOn export still imports with an .html name",
           nion_bookmarks_read_file(v1, 5000, round, &rs, NULL));
        want_uint("round trip keeps both entries", round->len, 2);
        g_ptr_array_free(round, TRUE);
        g_free(v1);

        /* The same real fixture, through the path the UI actually calls. */
        gchar *ff_path = fixture(dir, "firefox-profile.html");
        GPtrArray *via_read = g_ptr_array_new_with_free_func(
            (GDestroyNotify)nion_bookmark_entry_free);
        NionBookmarkImportStats via_stats;
        nion_bookmark_import_stats_clear(&via_stats);
        ok("read_file routes an HTML export to the Netscape parser",
           nion_bookmarks_read_file(ff_path, 5000, via_read, &via_stats, NULL));
        want_uint("read_file sees every entry", via_read->len, 10);
        g_ptr_array_free(via_read, TRUE);
        g_free(ff_path);

        /* Clean up the temporary directory, not the user's files. */
        gchar *empty2 = g_build_filename(tmpdir, "empty.html", NULL);
        gchar *notes2 = g_build_filename(tmpdir, "notes.html", NULL);
        g_unlink(empty2);
        g_unlink(notes2);
        g_free(empty2);
        g_free(notes2);
        g_rmdir(tmpdir);
        g_free(tmpdir);
    }

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
