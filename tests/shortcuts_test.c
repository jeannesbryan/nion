/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the keyboard shortcut reference (v2.3.12).
 *
 * The risk this guards against is not a crash: it is a help window that quietly
 * lies. A reference that lists an action nobody bound, or omits half the bound
 * ones, is worse than nothing because it teaches the user keystrokes that do not
 * work and hides ones that do.
 *
 * So the check is a two-way comparison against src/main.c, which is where the
 * accelerators are actually registered:
 *   - every row must name an action that is bound;
 *   - every bound action must have a row.
 * The keystrokes themselves are not compared, because the table does not store
 * them: the window asks GTK at display time.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <string.h>

#include "shortcuts.h"

static gint failures = 0;
static gint checks = 0;

static void
ok(gboolean condition, const gchar *fmt, ...)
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

/* Actions bound to an accelerator in main.c. */
static GHashTable *
bound_actions(const gchar *main_c_path)
{
    gchar *text = NULL;
    if (!g_file_get_contents(main_c_path, &text, NULL, NULL))
        return NULL;

    GHashTable *set = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GRegex *re = g_regex_new(
        "gtk_application_set_accels_for_action\\s*\\(\\s*app->application\\s*,"
        "\\s*\"([^\"]+)\"", 0, 0, NULL);
    GMatchInfo *mi = NULL;
    g_regex_match(re, text, 0, &mi);
    while (g_match_info_matches(mi)) {
        gchar *action = g_match_info_fetch(mi, 1);
        g_hash_table_add(set, action);
        g_match_info_next(mi, NULL);
    }
    g_match_info_free(mi);
    g_regex_unref(re);
    g_free(text);
    return set;
}

static void
test_every_row_describes_a_real_action(GHashTable *bound)
{
    for (guint i = 0; i < nion_shortcuts_count(); i++) {
        const NionShortcutEntry *e = nion_shortcuts_entry(i);
        ok(e != NULL, "row %u is missing", i);
        if (!e)
            continue;
        ok(g_hash_table_contains(bound, e->action),
           "the reference lists %s, which has no accelerator registered in main.c, "
           "so the row would show a shortcut that does nothing", e->action);
    }
}

static void
test_every_bound_action_has_a_row(GHashTable *bound)
{
    GHashTableIter it;
    gpointer key;
    g_hash_table_iter_init(&it, bound);
    while (g_hash_table_iter_next(&it, &key, NULL)) {
        const gchar *action = key;
        gboolean found = FALSE;
        for (guint i = 0; i < nion_shortcuts_count(); i++) {
            const NionShortcutEntry *e = nion_shortcuts_entry(i);
            if (e && g_strcmp0(e->action, action) == 0) {
                found = TRUE;
                break;
            }
        }
        ok(found, "%s is bound but has no row in the reference, so its shortcut "
                  "stays undiscoverable", action);
    }
}

static void
test_no_duplicate_rows(void)
{
    for (guint i = 0; i < nion_shortcuts_count(); i++) {
        const NionShortcutEntry *a = nion_shortcuts_entry(i);
        if (!a)
            continue;
        for (guint j = i + 1; j < nion_shortcuts_count(); j++) {
            const NionShortcutEntry *b = nion_shortcuts_entry(j);
            if (b && g_strcmp0(a->action, b->action) == 0)
                ok(FALSE, "%s appears twice in the reference", a->action);
        }
    }
    checks++;
}

static gboolean
known_section(const gchar *section)
{
    for (guint i = 0; i < nion_shortcuts_section_count(); i++) {
        if (g_strcmp0(nion_shortcuts_section(i), section) == 0)
            return TRUE;
    }
    return FALSE;
}

static void
test_sections_and_titles(void)
{
    for (guint i = 0; i < nion_shortcuts_count(); i++) {
        const NionShortcutEntry *e = nion_shortcuts_entry(i);
        if (!e)
            continue;
        ok(known_section(e->section),
           "%s is filed under \"%s\", which is not a section the window draws",
           e->action, e->section);
        ok(e->title && *e->title,
           "%s has no title, so the row would be blank", e->action);

        /* The 2.3.9 lesson, applied before it can happen again: GTK renders the
         * keystroke beside the title, so a title that names a key prints it
         * twice. */
        gchar *lower = e->title ? g_ascii_strdown(e->title, -1) : g_strdup("");
        ok(strstr(lower, "ctrl+") == NULL && strstr(lower, "alt+") == NULL &&
           strstr(lower, "shift+") == NULL,
           "\"%s\" spells out a keystroke in its title, which the window would "
           "print twice", e->title ? e->title : "");
        g_free(lower);
    }
}

static void
test_index_bounds_are_safe(void)
{
    ok(nion_shortcuts_entry(nion_shortcuts_count()) == NULL,
       "asking past the last row returns NULL instead of reading memory");
    ok(nion_shortcuts_section(nion_shortcuts_section_count()) == NULL,
       "asking past the last section returns NULL");
    ok(nion_shortcuts_count() >= 20,
       "the reference has only %u rows, which is far fewer than the actions bound",
       nion_shortcuts_count());
}

int
main(int argc, char **argv)
{
    if (argc < 2) {
        g_printerr("usage: %s path/to/main.c\n", argv[0]);
        return 2;
    }

    GHashTable *bound = bound_actions(argv[1]);
    if (!bound) {
        g_printerr("FAIL: could not read %s\n", argv[1]);
        return 2;
    }
    ok(g_hash_table_size(bound) >= 20,
       "only %u accelerators were found in main.c, so the comparison is not "
       "reading the real file", g_hash_table_size(bound));

    test_every_row_describes_a_real_action(bound);
    test_every_bound_action_has_a_row(bound);
    test_no_duplicate_rows();
    test_sections_and_titles();
    test_index_bounds_are_safe();

    g_hash_table_destroy(bound);

    g_print("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
