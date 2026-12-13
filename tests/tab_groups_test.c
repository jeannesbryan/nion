/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #6 — named tab groups: what is stored, what is refused, and what a
 * hand-edited file is allowed to make the browser do.
 *
 * Links the real src/tab-groups.c. No display: the module has no GTK in it.
 */

#include "tab-groups.h"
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

static void want_str(const char *label, const gchar *got, const gchar *want)
{
    checks++;
    if (g_strcmp0(got, want) != 0) {
        failed++;
        fprintf(stderr, "MELESET %s: got '%s', want '%s'\n", label,
                got ? got : "(null)", want ? want : "(null)");
    }
}

static NionTabGroup *
group_new(const char *name, const char *const *uris)
{
    NionTabGroup *group = g_new0(NionTabGroup, 1);
    group->name = g_strdup(name);
    guint n = 0;
    while (uris && uris[n])
        n++;
    group->n_uris = n;
    group->uris = g_new0(gchar *, n + 1);
    for (guint i = 0; i < n; i++)
        group->uris[i] = g_strdup(uris[i]);
    return group;
}

int main(void)
{
    /* ---- the name is display text ---- */
    gchar *n1 = nion_tab_group_clean_name("   Reading   ");
    want_str("name is trimmed", n1, "Reading");
    g_free(n1);

    gchar *n2 = nion_tab_group_clean_name("a\nb\tc");
    want_str("newlines and tabs become one space", n2, "a b c");
    g_free(n2);

    gchar *n3 = nion_tab_group_clean_name("..\\..\\etc\\passwd");
    want_str("a path-looking name is kept as text", n3, "..\\..\\etc\\passwd");
    g_free(n3);

    gchar *n4 = nion_tab_group_clean_name("../../etc/passwd");
    want_str("slashes survive as characters", n4, "../../etc/passwd");
    g_free(n4);

    gchar *longname = g_strnfill(200, 'x');
    gchar *n5 = nion_tab_group_clean_name(longname);
    want_uint("name is cut to the limit",
              (guint)g_utf8_strlen(n5, -1), NION_TAB_GROUP_NAME_MAX_CHARS);
    g_free(n5);
    g_free(longname);

    ok("empty name refused", nion_tab_group_clean_name("") == NULL);
    ok("whitespace-only name refused", nion_tab_group_clean_name(" \n\t ") == NULL);
    ok("NULL name refused", nion_tab_group_clean_name(NULL) == NULL);

    /* Multi-byte characters are counted as characters, not bytes, and the cut
     * lands on a boundary: a truncated UTF-8 sequence would break the INI file. */
    gchar *utf8 = g_strdup("");
    for (int i = 0; i < 100; i++) {
        gchar *next = g_strconcat(utf8, "é", NULL);
        g_free(utf8);
        utf8 = next;
    }
    gchar *n6 = nion_tab_group_clean_name(utf8);
    ok("multi-byte name survives the cut", n6 && g_utf8_validate(n6, -1, NULL));
    want_uint("multi-byte name is cut by characters", (guint)g_utf8_strlen(n6, -1),
              NION_TAB_GROUP_NAME_MAX_CHARS);
    g_free(n6);
    g_free(utf8);

    gchar *bad = g_strdup("ok");
    g_free(bad);
    gchar invalid_bytes[] = { 'a', (char)0xFF, 'b', 0 };
    gchar *n7 = nion_tab_group_clean_name(invalid_bytes);
    ok("invalid UTF-8 does not reach the file", n7 && g_utf8_validate(n7, -1, NULL));
    g_free(n7);

    /* ---- round trip ---- */
    gchar *tmpdir = g_dir_make_tmp("nion-tabgroups-XXXXXX", NULL);
    ok("temp dir created", tmpdir != NULL);
    if (!tmpdir)
        return 1;
    gchar *file = g_build_filename(tmpdir, "tab-groups.ini", NULL);

    const char *reading_uris[] = { "https://example.com/a", "https://example.com/b", NULL };
    const char *work_uris[] = { "https://work.example.org/", NULL };
    GPtrArray *groups = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
    g_ptr_array_add(groups, group_new("Reading", reading_uris));
    g_ptr_array_add(groups, group_new("Work", work_uris));

    GError *error = NULL;
    want_uint("two groups written", nion_tab_groups_write(file, groups, &error), 2);
    ok("no error on write", error == NULL);
    g_clear_error(&error);

    GPtrArray *read_back = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
    NionTabGroupStats stats;
    nion_tab_group_stats_clear(&stats);
    ok("round trip reads", nion_tab_groups_read(file, read_back, &stats, &error));
    g_clear_error(&error);
    want_uint("two groups read", read_back->len, 2);
    if (read_back->len == 2) {
        NionTabGroup *first = g_ptr_array_index(read_back, 0);
        want_str("first group name", first->name, "Reading");
        want_uint("first group keeps both addresses", first->n_uris, 2);
        want_str("address order is preserved", first->uris[0], "https://example.com/a");
        want_str("second address", first->uris[1], "https://example.com/b");
        NionTabGroup *second = g_ptr_array_index(read_back, 1);
        want_str("second group name", second->name, "Work");
    }
    g_ptr_array_free(read_back, TRUE);
    g_ptr_array_free(groups, TRUE);

    /* ---- what is refused on the way in ---- */
    {
        const char *bad_uris[] = { "javascript:alert(1)", "https://good.example/", NULL };
        const char *none[] = { NULL };
        GPtrArray *in = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
        g_ptr_array_add(in, group_new("Mixed", bad_uris));
        g_ptr_array_add(in, group_new("   ", none));      /* no name */
        g_ptr_array_add(in, group_new("Empty", none));    /* no addresses */
        want_uint("only usable groups are written", nion_tab_groups_write(file, in, &error), 1);
        g_clear_error(&error);
        g_ptr_array_free(in, TRUE);

        /* The written file itself must not contain the refused address. Reading it
         * back is not enough: the reader validates too, so a broken write would be
         * hidden by a working read. This is the assertion that makes the write-side
         * guard observable. */
        gchar *written = NULL;
        gsize written_len = 0;
        ok("the written file can be read as text",
           g_file_get_contents(file, &written, &written_len, NULL));
        ok("a refused address never reaches the file",
           written && !strstr(written, "javascript:"));
        g_free(written);

        GPtrArray *back = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
        nion_tab_group_stats_clear(&stats);
        ok("file with one group reads", nion_tab_groups_read(file, back, &stats, &error));
        g_clear_error(&error);
        want_uint("one group stored", back->len, 1);
        if (back->len == 1) {
            NionTabGroup *only = g_ptr_array_index(back, 0);
            want_uint("script address dropped on write", only->n_uris, 1);
            want_str("the valid address is kept", only->uris[0], "https://good.example/");
        }
        g_ptr_array_free(back, TRUE);
    }

    /* ---- what a hand-edited file may do ---- */
    {
        gchar *hand = g_build_filename(tmpdir, "hand.ini", NULL);
        g_file_set_contents(hand,
            "[Groups]\nformat=1\ncount=2\n"
            "[Group-0]\nname=Edited\nuris=2\n"
            "uri-0=https://ok.example/\nuri-1=javascript:alert(1)\n"
            "[Group-1]\nname=Nothing\nuris=1\nuri-0=not-a-uri\n",
            -1, NULL);

        GPtrArray *back = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
        nion_tab_group_stats_clear(&stats);
        ok("hand-edited file reads", nion_tab_groups_read(hand, back, &stats, &error));
        g_clear_error(&error);
        want_uint("only the group with one usable address survives", back->len, 1);
        /* Two, not one: the first group has a script address and the second has
         * "not-a-uri". My first expectation said one and the harness said two. */
        want_uint("refused addresses are counted", stats.uris_skipped, 2);
        want_uint("the emptied group is counted", stats.groups_skipped, 1);
        if (back->len == 1) {
            NionTabGroup *g0 = g_ptr_array_index(back, 0);
            want_uint("script addresses are never read back", g0->n_uris, 1);
        }
        g_ptr_array_free(back, TRUE);

        /* A file from a future version is refused outright, not guessed at. */
        gchar *future = g_build_filename(tmpdir, "future.ini", NULL);
        g_file_set_contents(future, "[Groups]\nformat=99\ncount=0\n", -1, NULL);
        GPtrArray *none_back = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
        nion_tab_group_stats_clear(&stats);
        ok("a newer format is refused",
           !nion_tab_groups_read(future, none_back, &stats, &error));
        ok("refusal comes with a reason", error != NULL);
        g_clear_error(&error);
        g_ptr_array_free(none_back, TRUE);
        g_unlink(future);
        g_free(future);

        g_unlink(hand);
        g_free(hand);
    }

    /* ---- no file yet is not a failure ---- */
    {
        gchar *missing = g_build_filename(tmpdir, "does-not-exist.ini", NULL);
        GPtrArray *back = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
        nion_tab_group_stats_clear(&stats);
        ok("a missing file is an empty list, not an error",
           nion_tab_groups_read(missing, back, &stats, &error));
        ok("no error for a missing file", error == NULL);
        want_uint("no groups read", back->len, 0);
        g_clear_error(&error);
        g_ptr_array_free(back, TRUE);
        g_free(missing);
    }

    /* ---- the name is never a path ---- */
    {
        gchar *dir2 = g_dir_make_tmp("nion-tabgroups-path-XXXXXX", NULL);
        ok("second temp dir created", dir2 != NULL);
        if (dir2) {
            gchar *target = g_build_filename(dir2, "tab-groups.ini", NULL);
            const char *uris[] = { "https://example.com/", NULL };
            GPtrArray *in = g_ptr_array_new_with_free_func((GDestroyNotify)nion_tab_group_free);
            g_ptr_array_add(in, group_new("../../../escaped", uris));
            nion_tab_groups_write(target, in, &error);
            g_clear_error(&error);
            g_ptr_array_free(in, TRUE);

            /* Exactly one file in the directory: nothing escaped, nothing else was
             * created. A group name is a label, never a component of the path. */
            GDir *d = g_dir_open(dir2, 0, NULL);
            guint files = 0;
            const gchar *entry = NULL;
            while (d && (entry = g_dir_read_name(d)))
                files++;
            if (d)
                g_dir_close(d);
            want_uint("only the intended file exists", files, 1);

            gchar *outside = g_build_filename(dir2, "..", "escaped.ini", NULL);
            ok("nothing was written outside the directory", !g_file_test(outside, G_FILE_TEST_EXISTS));
            g_free(outside);

            g_unlink(target);
            g_free(target);
            g_rmdir(dir2);
            g_free(dir2);
        }
    }

    g_unlink(file);
    g_free(file);
    g_rmdir(tmpdir);
    g_free(tmpdir);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
