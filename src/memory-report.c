#include "memory-report.h"

#include <stdio.h>
#include <string.h>

/* ---- /proc parsing ------------------------------------------------------
 *
 * Two files matter:
 *   /proc/<pid>/stat    field 4 is PPID. Field 2 is the command in parentheses
 *                       and may itself contain spaces and parentheses, so the
 *                       fields are counted from the LAST ')' rather than by
 *                       splitting on whitespace from the start. A naive split
 *                       misreads the parent of any process named like
 *                       "WebKitWebProces(s)".
 *   /proc/<pid>/status  "VmRSS:\t   312345 kB"
 *
 * Both are parsed as text on purpose: this runs at most every second in a small
 * browser and correctness matters more than shaving microseconds.
 */

static gint
read_parent_pid(const gchar *proc_root, const gchar *pid_name)
{
    gchar *path = g_strdup_printf("%s/%s/stat", proc_root, pid_name);
    gchar *contents = NULL;
    if (!g_file_get_contents(path, &contents, NULL, NULL)) {
        g_free(path);
        return -1;
    }
    g_free(path);

    gint parent = -1;
    const gchar *close_paren = strrchr(contents, ')');
    if (close_paren) {
        gchar state = 0;
        /* After ')' come: state, ppid, ... */
        if (sscanf(close_paren + 1, " %c %d", &state, &parent) != 2)
            parent = -1;
    }
    g_free(contents);
    return parent;
}

static guint64
read_rss_bytes(const gchar *proc_root, const gchar *pid_name)
{
    gchar *path = g_strdup_printf("%s/%s/status", proc_root, pid_name);
    gchar *contents = NULL;
    if (!g_file_get_contents(path, &contents, NULL, NULL)) {
        g_free(path);
        return 0;
    }
    g_free(path);

    guint64 bytes = 0;
    gchar **lines = g_strsplit(contents, "\n", -1);
    for (guint i = 0; lines[i]; i++) {
        if (g_str_has_prefix(lines[i], "VmRSS:")) {
            guint64 kb = 0;
            if (sscanf(lines[i], "VmRSS: %" G_GUINT64_FORMAT " kB", &kb) == 1)
                bytes = kb * 1024u;
            break;
        }
    }
    g_strfreev(lines);
    g_free(contents);
    return bytes;
}

/* Members of the tree, found by repeated passes: a child whose parent is
 * already known joins the next pass. Process trees here are shallow (a browser
 * and its helpers), so this settles in two or three passes. */
static GPtrArray *
collect_tree(const gchar *proc_root, gint root_pid)
{
    GPtrArray *tree = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(tree, g_strdup_printf("%d", root_pid));

    GDir *dir = g_dir_open(proc_root, 0, NULL);
    if (!dir)
        return tree;

    GArray *candidates = g_array_new(FALSE, FALSE, sizeof(gint));
    const gchar *name;
    while ((name = g_dir_read_name(dir)) != NULL) {
        if (!g_ascii_isdigit(name[0]))
            continue;
        gint pid = atoi(name);
        if (pid > 0)
            g_array_append_val(candidates, pid);
    }
    g_dir_close(dir);

    gboolean grew = TRUE;
    while (grew) {
        grew = FALSE;
        for (guint i = 0; i < candidates->len; i++) {
            gint pid = g_array_index(candidates, gint, i);
            if (pid <= 0)
                continue;
            gchar *pid_name = g_strdup_printf("%d", pid);
            gboolean known = FALSE;
            for (guint j = 0; j < tree->len; j++) {
                if (g_strcmp0(g_ptr_array_index(tree, j), pid_name) == 0) {
                    known = TRUE;
                    break;
                }
            }
            if (known) {
                g_free(pid_name);
                continue;
            }
            gint parent = read_parent_pid(proc_root, pid_name);
            gboolean parent_known = FALSE;
            if (parent > 0) {
                gchar *parent_name = g_strdup_printf("%d", parent);
                for (guint j = 0; j < tree->len; j++) {
                    if (g_strcmp0(g_ptr_array_index(tree, j), parent_name) == 0) {
                        parent_known = TRUE;
                        break;
                    }
                }
                g_free(parent_name);
            }
            if (parent_known) {
                g_ptr_array_add(tree, pid_name);
                grew = TRUE;
            } else {
                g_free(pid_name);
            }
        }
    }

    g_array_free(candidates, TRUE);
    return tree;
}

guint64
nion_memory_tree_rss(const gchar *proc_root, gint root_pid)
{
    if (!proc_root || root_pid <= 0)
        return 0;

    GPtrArray *tree = collect_tree(proc_root, root_pid);
    guint64 total = 0;
    for (guint i = 0; i < tree->len; i++)
        total += read_rss_bytes(proc_root, g_ptr_array_index(tree, i));
    g_ptr_array_free(tree, TRUE);
    return total;
}

/* ---- wording ------------------------------------------------------------ */

gchar *
nion_memory_human(guint64 bytes)
{
    if (bytes == 0)
        return NULL;

    const guint64 mib = 1024ull * 1024ull;
    const guint64 gib = 1024ull * mib;
    if (bytes >= gib)
        return g_strdup_printf("%.1f GB", (double)bytes / (double)gib);
    if (bytes >= mib)
        return g_strdup_printf("%" G_GUINT64_FORMAT " MB", (bytes + mib / 2) / mib);
    return g_strdup_printf("%" G_GUINT64_FORMAT " KB", (bytes + 512) / 1024);
}

void
nion_memory_tile_text(guint64 bytes, guint tabs, guint suspended,
                      gchar **value, gchar **detail)
{
    gchar *human = nion_memory_human(bytes);

    if (!human) {
        /* Rule 1: no number without a reading. Saying "0 MB" would be a lie of
         * a different kind, and a reassuring one. */
        if (value)
            *value = g_strdup("Not measured");
        if (detail)
            *detail = g_strdup("NiOn could not read its own memory use from the "
                               "system, so this page does not guess at a figure.");
        return;
    }

    if (value)
        *value = human;
    else
        g_free(human);

    if (!detail)
        return;

    /* Rule 2: name what was measured. This is resident memory of NiOn and the
     * web processes it spawned; it is not the machine's free RAM. */
    if (tabs == 0) {
        *detail = g_strdup("Resident memory of NiOn and its page processes. "
                           "No tabs are open.");
    } else if (suspended > 0) {
        *detail = g_strdup_printf(
            "Resident memory of NiOn and its page processes. "
            "%u of %u tabs are suspended and have given their memory back.",
            suspended, tabs);
    } else {
        *detail = g_strdup_printf(
            "Resident memory of NiOn and its page processes. "
            "None of the %u open tabs is suspended yet.", tabs);
    }
}
