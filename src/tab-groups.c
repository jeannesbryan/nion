/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #6 — named tab groups: storage and validation. No GTK. */

#include "tab-groups.h"

#include "navigation.h"
#include "types.h"
#include "util.h"

#include <glib/gstdio.h>
#include <string.h>

void nion_tab_group_stats_clear(NionTabGroupStats *stats)
{
    if (stats)
        memset(stats, 0, sizeof(*stats));
}

void nion_tab_group_free(NionTabGroup *group)
{
    if (!group)
        return;
    g_free(group->name);
    for (guint i = 0; i < group->n_uris; i++)
        g_free(group->uris[i]);
    g_free(group->uris);
    g_free(group);
}

gchar *nion_tab_group_clean_name(const gchar *raw)
{
    if (!raw)
        return NULL;

    GString *out = g_string_sized_new(strlen(raw) + 1);
    gboolean pending_space = FALSE;
    for (const gchar *p = raw; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (c == 0 || !g_unichar_validate(c)) {
            /* Invalid UTF-8 in a name would make the whole INI file unreadable. */
            continue;
        }
        if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
            pending_space = TRUE;
            continue;
        }
        if (pending_space && out->len > 0)
            g_string_append_c(out, ' ');
        pending_space = FALSE;
        g_string_append_unichar(out, c);
    }

    /* Trim to the documented length on a character boundary, not a byte one. */
    if (g_utf8_strlen(out->str, -1) > NION_TAB_GROUP_NAME_MAX_CHARS) {
        const gchar *cut = g_utf8_offset_to_pointer(out->str, NION_TAB_GROUP_NAME_MAX_CHARS);
        g_string_truncate(out, (gsize)(cut - out->str));
    }

    g_strstrip(out->str);
    if (out->len == 0) {
        g_string_free(out, TRUE);
        return NULL;
    }
    return g_string_free(out, FALSE);
}

guint nion_tab_groups_write(const gchar *path, const GPtrArray *groups, GError **error)
{
    if (error)
        *error = NULL;
    if (!path || !*path) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "There is nowhere to store tab groups.");
        return 0;
    }

    GKeyFile *key_file = g_key_file_new();
    g_key_file_set_integer(key_file, "Groups", "format", NION_TAB_GROUP_FORMAT);

    guint written = 0;
    guint offered = groups ? groups->len : 0;
    for (guint i = 0; i < offered && written < NION_MAX_TAB_GROUPS; i++) {
        const NionTabGroup *group = g_ptr_array_index(groups, i);
        if (!group)
            continue;

        gchar *name = nion_tab_group_clean_name(group->name);
        if (!name)
            continue; /* no name, no group */

        /* Addresses are checked again here: the caller is not trusted to have
         * done it, and this is the last point before the file exists. */
        GPtrArray *kept = g_ptr_array_new_with_free_func(g_free);
        for (guint u = 0; u < group->n_uris && kept->len < NION_MAX_TAB_GROUP_URIS; u++) {
            const gchar *uri = group->uris ? group->uris[u] : NULL;
            if (!uri || !*uri || strlen(uri) > NION_MAX_SAVED_URI_BYTES)
                continue;
            gchar *message = NULL;
            gboolean valid = nion_validate_uri(uri, &message);
            g_free(message);
            if (valid)
                g_ptr_array_add(kept, g_strdup(uri));
        }
        if (kept->len == 0) {
            g_ptr_array_free(kept, TRUE);
            g_free(name);
            continue; /* an entry that opens nothing is not stored */
        }

        gchar *prefix = g_strdup_printf("Group-%u", written);
        g_key_file_set_string(key_file, prefix, "name", name);
        g_key_file_set_integer(key_file, prefix, "uris", (gint)kept->len);
        for (guint u = 0; u < kept->len; u++) {
            gchar *key = g_strdup_printf("uri-%u", u);
            g_key_file_set_string(key_file, prefix, key, g_ptr_array_index(kept, u));
            g_free(key);
        }
        g_free(prefix);
        g_free(name);
        g_ptr_array_free(kept, TRUE);
        written++;
    }

    g_key_file_set_integer(key_file, "Groups", "count", (gint)written);
    gboolean ok = nion_write_key_file_atomic(key_file, path);
    g_key_file_free(key_file);

    if (!ok) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "The tab group file could not be written.");
        return 0;
    }
    return written;
}

gboolean nion_tab_groups_read(const gchar *path, GPtrArray *out,
                              NionTabGroupStats *stats, GError **error)
{
    if (error)
        *error = NULL;
    if (stats)
        nion_tab_group_stats_clear(stats);

    if (!path || !*path || !out) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "There is nowhere to read tab groups from.");
        return FALSE;
    }

    /* No file yet is not a failure: it means this profile has no groups. */
    if (!g_file_test(path, G_FILE_TEST_EXISTS))
        return TRUE;

    if (!nion_profile_file_within_limit(path, NION_MAX_TAB_GROUPS_FILE_BYTES)) {
        nion_quarantine_profile_file(path, "tab groups");
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The tab group file was too large and was set aside.");
        return FALSE;
    }

    GKeyFile *key_file = g_key_file_new();
    if (!g_key_file_load_from_file(key_file, path, G_KEY_FILE_NONE, error)) {
        g_key_file_free(key_file);
        nion_quarantine_profile_file(path, "tab groups");
        return FALSE;
    }

    GError *local = NULL;
    gint format = g_key_file_get_integer(key_file, "Groups", "format", &local);
    if (local || format != NION_TAB_GROUP_FORMAT) {
        g_clear_error(&local);
        g_key_file_free(key_file);
        nion_quarantine_profile_file(path, "tab groups");
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "This tab group file was written by another NiOn version.");
        return FALSE;
    }

    local = NULL;
    gint declared = g_key_file_get_integer(key_file, "Groups", "count", &local);
    if (local || declared < 0) {
        g_clear_error(&local);
        g_key_file_free(key_file);
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The tab group file does not say how many groups it holds.");
        return FALSE;
    }
    if ((guint)declared > NION_MAX_TAB_GROUPS)
        declared = NION_MAX_TAB_GROUPS;

    for (gint i = 0; i < declared; i++) {
        gchar *prefix = g_strdup_printf("Group-%d", i);
        gchar *raw_name = g_key_file_get_string(key_file, prefix, "name", NULL);
        gchar *name = nion_tab_group_clean_name(raw_name);
        g_free(raw_name);

        if (!name) {
            if (stats)
                stats->groups_skipped++;
            g_free(prefix);
            continue;
        }

        gint uri_count = g_key_file_get_integer(key_file, prefix, "uris", NULL);
        if (uri_count < 0)
            uri_count = 0;
        if (uri_count > NION_MAX_TAB_GROUP_URIS)
            uri_count = NION_MAX_TAB_GROUP_URIS;

        GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
        for (gint u = 0; u < uri_count; u++) {
            gchar *key = g_strdup_printf("uri-%d", u);
            gchar *uri = g_key_file_get_string(key_file, prefix, key, NULL);
            g_free(key);
            if (!uri || !*uri) {
                g_free(uri);
                if (stats)
                    stats->uris_skipped++;
                continue;
            }
            gchar *message = NULL;
            gboolean valid = strlen(uri) <= NION_MAX_SAVED_URI_BYTES &&
                             nion_validate_uri(uri, &message);
            g_free(message);
            if (!valid) {
                /* Counted, not swallowed: a group that lost an address must not
                 * look like a group that always had fewer. */
                if (stats)
                    stats->uris_skipped++;
                g_free(uri);
                continue;
            }
            g_ptr_array_add(uris, uri);
        }

        if (uris->len == 0) {
            if (stats)
                stats->groups_skipped++;
            g_free(name);
            g_ptr_array_free(uris, TRUE);
            g_free(prefix);
            continue;
        }

        NionTabGroup *group = g_new0(NionTabGroup, 1);
        group->name = name;
        group->n_uris = uris->len;
        group->uris = (gchar **)g_ptr_array_free(uris, FALSE);
        g_ptr_array_add(out, group);
        if (stats)
            stats->groups_read++;
        g_free(prefix);
    }

    g_key_file_free(key_file);
    return TRUE;
}
