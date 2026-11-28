/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the memory report (v2.3.11).
 *
 * Two things are worth guarding here. The parsing, because /proc/stat puts the
 * command name in parentheses and a process may be called anything, so the
 * parent field has to be counted from the last ')'. And the wording, because the
 * dashboard's whole promise is that a figure appears only when it was read: a
 * failed reading must say "Not measured", never "0 MB".
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "memory-report.h"

static gint failures = 0;
static gint checks = 0;

static void
ok(gboolean condition, const gchar *what)
{
    checks++;
    if (!condition) {
        failures++;
        g_printerr("FAIL: %s\n", what);
    }
}

static void
write_file(const gchar *dir, const gchar *pid, const gchar *name, const gchar *body)
{
    gchar *pid_dir = g_build_filename(dir, pid, NULL);
    g_mkdir_with_parents(pid_dir, 0700);
    gchar *path = g_build_filename(pid_dir, name, NULL);
    g_file_set_contents(path, body, -1, NULL);
    g_free(path);
    g_free(pid_dir);
}

/* A fake process: pid, parent, and RSS in kB. */
static void
fake_process(const gchar *root, const gchar *pid, gint parent, guint rss_kb,
             const gchar *comm)
{
    /* Real /proc/<pid>/stat layout: "pid (comm) state ppid pgrp ...". The first
     * version of this fixture wrote "comm (S) ppid", which is not what the kernel
     * produces, and the tree silently failed to form while the test still looked
     * plausible. A fixture that does not match the real format tests nothing. */
    gchar *stat = g_strdup_printf("%s (%s) S %d 0 0 0\n", pid, comm, parent);
    write_file(root, pid, "stat", stat);
    g_free(stat);

    gchar *status = g_strdup_printf("Name:\t%s\nVmRSS:\t  %u kB\nThreads:\t4\n",
                                    comm, rss_kb);
    write_file(root, pid, "status", status);
    g_free(status);
}

static gchar *
new_fixture(void)
{
    return g_dir_make_tmp("nion-memtest-XXXXXX", NULL);
}

/* ---------------------------------------------------------------- *
 * Reading the tree
 * ---------------------------------------------------------------- */

static void
test_sums_the_whole_tree(void)
{
    gchar *root = new_fixture();
    fake_process(root, "100", 1, 10240, "nion");           /* 10 MB */
    fake_process(root, "101", 100, 51200, "WebKitWebProcess"); /* 50 MB */
    fake_process(root, "102", 101, 2048, "WebKitNetworkProcess"); /* 2 MB */
    fake_process(root, "999", 1, 8192, "unrelated");        /* not ours */

    guint64 rss = nion_memory_tree_rss(root, 100);
    ok(rss == (10ull + 50ull + 2ull) * 1024ull * 1024ull,
       "the tree total covers the browser and its descendants, and excludes strangers");

    g_free(root);
}

static void
test_parent_parsing_survives_odd_process_names(void)
{
    gchar *root = new_fixture();
    fake_process(root, "200", 1, 1024, "nion");
    /* Parentheses and spaces in the command name: a naive whitespace split
     * would read the wrong field and lose this child from the tree. */
    fake_process(root, "201", 200, 1024, "WebKitWebProces(s) helper (x)");

    guint64 rss = nion_memory_tree_rss(root, 200);
    ok(rss == 2ull * 1024ull * 1024ull,
       "a child whose command name contains parentheses is still counted");

    g_free(root);
}

static void
test_missing_root_is_not_a_measurement(void)
{
    gchar *root = new_fixture();
    fake_process(root, "300", 1, 1024, "nion");

    ok(nion_memory_tree_rss(root, 4242) == 0,
       "a process that is not running yields 0, which callers must read as unmeasured");
    ok(nion_memory_tree_rss(root, 0) == 0, "pid 0 is refused");
    ok(nion_memory_tree_rss(NULL, 300) == 0, "a missing proc root is refused");
    ok(nion_memory_tree_rss("/nonexistent-proc", 300) == 0,
       "an unreadable proc root is refused");

    g_free(root);
}

static void
test_process_without_status_is_skipped(void)
{
    gchar *root = new_fixture();
    fake_process(root, "400", 1, 4096, "nion");
    /* A zombie or a process that exited mid-scan has a stat but no usable RSS. */
    write_file(root, "401", "stat", "401 (kworker) S 400 0 0 0\n");

    guint64 rss = nion_memory_tree_rss(root, 400);
    ok(rss == 4ull * 1024ull * 1024ull,
       "a child without a readable status file contributes nothing instead of crashing");

    g_free(root);
}

/* ---------------------------------------------------------------- *
 * Wording
 * ---------------------------------------------------------------- */

static void
test_human_sizes(void)
{
    gchar *s = nion_memory_human(0);
    ok(s == NULL, "zero is not formatted, so callers cannot print \"0 B\" by accident");
    g_free(s);

    s = nion_memory_human(512ull * 1024ull);
    ok(g_strcmp0(s, "512 KB") == 0, "kilobytes are formatted as KB");
    g_free(s);

    s = nion_memory_human(312ull * 1024ull * 1024ull);
    ok(g_strcmp0(s, "312 MB") == 0, "megabytes are rounded to whole MB");
    g_free(s);

    s = nion_memory_human(1153ull * 1024ull * 1024ull);
    ok(g_strcmp0(s, "1.1 GB") == 0, "gigabytes keep one decimal");
    g_free(s);
}

static void
test_unmeasured_never_shows_a_number(void)
{
    gchar *value = NULL, *detail = NULL;
    nion_memory_tile_text(0, 3, 1, &value, &detail);
    ok(g_strcmp0(value, "Not measured") == 0,
       "a failed reading says Not measured instead of a reassuring number");
    ok(strstr(value, "0") == NULL, "the unmeasured value contains no digit");
    ok(strstr(detail, "does not guess") != NULL,
       "the detail explains why no figure is shown");
    g_free(value);
    g_free(detail);
}

static void
test_measured_reports_tabs_honestly(void)
{
    const guint64 mb = 1024ull * 1024ull;

    gchar *value = NULL, *detail = NULL;
    nion_memory_tile_text(312ull * mb, 5, 2, &value, &detail);
    ok(g_strcmp0(value, "312 MB") == 0, "the measured value is the reading");
    ok(strstr(detail, "2 of 5") != NULL, "the detail says how many of how many are suspended");
    /* Positive assertion, not a banned phrase. The first version only forbade
     * the lowercase string "free RAM", and the mutation that replaced the
     * sentence with "Free RAM: ..." walked straight past it, because a ban is
     * only as good as the exact casing someone happened to write. */
    ok(strstr(detail, "Resident memory") != NULL,
       "the detail names what was actually measured");
    gchar *lower = g_ascii_strdown(detail, -1);
    ok(strstr(lower, "free ram") == NULL,
       "resident memory is never described as free RAM");
    g_free(lower);
    g_free(value);
    g_free(detail);

    nion_memory_tile_text(312ull * mb, 4, 0, &value, &detail);
    ok(strstr(detail, "None of the 4") != NULL,
       "with nothing suspended the detail says so instead of implying a saving");
    g_free(value);
    g_free(detail);

    nion_memory_tile_text(312ull * mb, 0, 0, &value, &detail);
    ok(strstr(detail, "No tabs") != NULL, "with no tabs open the detail says so");
    g_free(value);
    g_free(detail);
}

int
main(void)
{
    test_sums_the_whole_tree();
    test_parent_parsing_survives_odd_process_names();
    test_missing_root_is_not_a_measurement();
    test_process_without_status_is_skipped();
    test_human_sizes();
    test_unmeasured_never_shows_a_number();
    test_measured_reports_tabs_honestly();

    g_print("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
