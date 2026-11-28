/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_BOOKMARKS_H
#define NION_BOOKMARKS_H

#include "types.h"

/* Bookmarks model, bookmarks window UI & toolbar state (extracted from
 * src/main.c, Phase 6, NiOn 2.0.0). */

void nion_bookmark_free(gpointer data);
void nion_load_bookmarks(NionApp *app);
void nion_save_bookmarks(NionApp *app);

/* Export to, and import from, a single local file the user picks (v2.3.13).
 * Not sync: nothing here touches the network, and no account exists.
 *
 * Both report what really happened. Import returns how many entries were added
 * and leaves the skipped counts in the out-parameter, because a partial import
 * that reads like a complete one is the failure mode that matters. */
guint nion_bookmarks_export_to(NionApp *app, const gchar *path, GError **error);

typedef struct {
    guint added;       /* entries appended to the list */
    guint duplicate;   /* entries already present, left alone */
    guint invalid_uri; /* entries the file offered that were not valid addresses */
    guint oversized;   /* entries whose address was too long */
    guint over_limit;  /* entries the file held beyond what the list accepts */
} NionBookmarkImportResult;

gboolean nion_bookmarks_import_from(NionApp *app, const gchar *path,
                                    NionBookmarkImportResult *result, GError **error);
void nion_update_bookmark_button(NionApp *app);

/* Public GAction handlers (registered by main.c's action table). */
void action_bookmark_page(GSimpleAction *action, GVariant *parameter, gpointer user_data);
void action_bookmarks(GSimpleAction *action, GVariant *parameter, gpointer user_data);

/* Public signal handler (connected by main.c's toolbar builder). */
void on_bookmark_toolbar_clicked(GtkButton *button, gpointer user_data);

/* ---- UI callback registration ---- */

/* UI/tab operations that still live in main.c. main.c registers
 * implementations so bookmarks.c never calls into main.c directly. */
typedef struct {
    NionTab *(*current_tab)(NionApp *app);
    NionTab *(*new_tab)(NionApp *app, const gchar *uri, gboolean select);
    void (*set_status)(NionApp *app, const gchar *text);
} NionBookmarkCallbacks;

void nion_bookmarks_set_callbacks(const NionBookmarkCallbacks *callbacks);

#endif /* NION_BOOKMARKS_H */
