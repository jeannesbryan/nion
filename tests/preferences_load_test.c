/* Copyright (C) 2026 Jeannes Bryan */

/* Round-trip of Reader preferences through nion_load_preferences. */

#include "types.h"
#include "settings.h"
#include "reader.h"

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

/* settings.c also contains the apply/save paths. The load test never calls
 * them, but the linker still needs the symbols. */
void nion_apply_privacy_settings(NionApp *app, WebKitSettings *settings)
{
    (void)app;
    (void)settings;
}
void nion_apply_site_javascript(NionTab *tab, const gchar *uri)
{
    (void)tab;
    (void)uri;
}
void nion_apply_cookie_policy(NionApp *app) { (void)app; }
void nion_save_session(NionApp *app, gboolean clean_shutdown)
{
    (void)app;
    (void)clean_shutdown;
}

int main(void)
{
    gchar *dir = g_dir_make_tmp("nion-prefs-XXXXXX", NULL);
    g_assert_nonnull(dir);
    gchar *path = g_build_filename(dir, "preferences.ini", NULL);

    GKeyFile *kf = g_key_file_new();
    g_key_file_set_boolean(kf, "General", "restore-session", FALSE);
    g_key_file_set_integer(kf, "Reader", "font-px", 22);
    g_key_file_set_integer(kf, "Reader", "measure-em", 40);
    g_key_file_set_string(kf, "Reader", "theme", "sepia");
    gsize length = 0;
    gchar *data = g_key_file_to_data(kf, &length, NULL);
    g_assert_true(g_file_set_contents(path, data, (gssize)length, NULL));
    g_free(data);
    g_key_file_free(kf);

    NionApp app;
    memset(&app, 0, sizeof(app));
    app.preferences_file = path;
    nion_load_preferences(&app);

    ok("restore-session survives", app.restore_session == FALSE);
    ok("missing https-only key keeps the default on", app.https_only == TRUE);
    ok("reader font survives", app.reader_font_px == 22);
    ok("reader measure survives", app.reader_measure_em == 40);
    ok("reader theme survives", app.reader_theme == NION_READER_THEME_SEPIA);

    g_free(app.search_engine);
    g_unlink(path);
    g_rmdir(dir);
    g_free(path);
    g_free(dir);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
