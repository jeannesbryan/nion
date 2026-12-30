/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Jeannes Bryan */

#include <gtk/gtk.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>   /* getpid() for the memory measurement (v2.3.11) */

#include "config.h"
#include "types.h"
#include "find-label.h"
#include "navigation.h"
#include "permission.h"
#include "per-site.h"
#include "privacy.h"
#include "reader.h"
#include "session.h"
#include "tabs.h"
#include "bookmarks.h"
#include "downloads.h"
#include "settings.h"
#include "onion-auth.h"
#include "tab-groups.h"
#include "bridge.h"
#include "site-data.h"
#include "app.h"
#include "memory-report.h"
#include "shortcuts.h"
#include "autocomplete.h"
#include "idn-guard.h"
#include "idn-banner.h"
#include "link-preview.h"
#include "content-filter.h"
#include "privacy-dashboard.h"
#include "data-saver.h"
#include "ui.h"

/* Tab creation / current-tab / status / action-table operations that
 * main.c still owns (Phase 7, NiOn 2.0.0). main.c registers
 * implementations via nion_ui_set_callbacks() so this module never
 * calls into main.c directly. */
static NionUiCallbacks cb;

/* Address bar autocomplete (v2.3.1). Defined further down, next to the code
 * that fills and dismisses the list; declared here because the address bar
 * setter, which sits above them, must be able to dismiss the list. */
static void nion_autocomplete_hide(NionApp *app);

static NionTab *
nion_new_tab(NionApp *app, const gchar *uri, gboolean select)
{
    return cb.new_tab ? cb.new_tab(app, uri, select) : NULL;
}

static NionTab *
nion_current_tab(NionApp *app)
{
    return cb.current_tab ? cb.current_tab(app) : NULL;
}

static void
nion_set_status(NionApp *app, const gchar *text)
{
    if (cb.set_status)
        cb.set_status(app, text);
}


/* Public wrapper: other modules report through this rather than through a
 * callback struct, because a status line is not a place where a silent no-op is
 * acceptable. */
void nion_show_status(NionApp *app, const gchar *text)
{
    nion_set_status(app, text);
}

static void
nion_install_actions(NionApp *app)
{
    if (cb.install_actions)
        cb.install_actions(app);
}

void
nion_ui_set_callbacks(const NionUiCallbacks *callbacks)
{
    if (callbacks)
        cb = *callbacks;
}

/* Local forward declarations (definitions below are used before the
 * definition; main.c used to provide these at file scope). */
static void nion_find_open(NionApp *app);
static void nion_find_close(NionApp *app);
static void nion_find_run(NionApp *app);
static void nion_set_zoom(NionApp *app, gdouble zoom);
static void nion_print_tab(NionTab *tab);

gchar *nion_http_origin_key(const gchar *uri)
{
    if (!nion_uri_is_http_clearnet(uri))
        return NULL;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return NULL;
    }

    const gchar *host = g_uri_get_host(parsed);
    gint port = g_uri_get_port(parsed);
    gchar *lower_host = host ? g_ascii_strdown(host, -1) : NULL;
    gchar *key = NULL;
    if (lower_host && *lower_host) {
        /* g_uri_get_port() returns -1 when the URI omitted the port. HTTP's
         * default is 80; recording -1 would split http://example.com from
         * http://example.com:80. */
        if (port < 0)
            port = 80;
        if (strchr(lower_host, ':'))
            key = g_strdup_printf("[%s]:%d", lower_host, port);
        else
            key = g_strdup_printf("%s:%d", lower_host, port);
    }

    g_free(lower_host);
    g_uri_unref(parsed);
    return key;
}

static gchar *nion_external_protocol_preview(const gchar *uri)
{
    if (!uri || !*uri)
        return g_strdup("(empty target)");

    if (!g_utf8_validate(uri, -1, NULL))
        return g_strdup("(target omitted: invalid UTF-8)");

    glong chars = g_utf8_strlen(uri, -1);
    if (chars <= 160)
        return g_strdup(uri);

    const gchar *end = g_utf8_offset_to_pointer(uri, 157);
    gchar *prefix = g_strndup(uri, (gsize)(end - uri));
    gchar *preview = g_strconcat(prefix, "…", NULL);
    g_free(prefix);
    return preview;
}

static void nion_external_protocol_prompt_free(NionExternalProtocolPrompt *prompt)
{
    if (!prompt)
        return;
    NionTab *tab = prompt->page
        ? g_object_get_data(G_OBJECT(prompt->page), "nion-tab") : NULL;
    if (tab && tab->app)
        tab->app->external_protocol_prompt_open = FALSE;
    g_clear_object(&prompt->page);
    g_clear_pointer(&prompt->uri, g_free);
    g_clear_pointer(&prompt->scheme, g_free);
    g_free(prompt);
}

static void on_external_protocol_launch_finished(GObject *source,
                                                 GAsyncResult *result,
                                                 gpointer user_data)
{
    (void)source;
    NionExternalProtocolPrompt *prompt = user_data;
    GError *error = NULL;
    gboolean launched = g_app_info_launch_default_for_uri_finish(result, &error);
    NionTab *tab = prompt && prompt->page
        ? g_object_get_data(G_OBJECT(prompt->page), "nion-tab") : NULL;

    if (tab && tab->app) {
        if (launched) {
            nion_set_status(tab->app, tab->app->tor_ready
                ? "● TOR CONNECTED — EXTERNAL APPLICATION OPENED OUTSIDE NION"
                : "○ TOR OFFLINE — EXTERNAL APPLICATION OPENED OUTSIDE NION");
        } else {
            gchar *status = g_strdup_printf("%s — EXTERNAL APPLICATION FAILED: %s",
                tab->app->tor_ready ? "● TOR CONNECTED" : "○ TOR OFFLINE",
                (error && error->message) ? error->message : "no handler available");
            nion_set_status(tab->app, status);
            g_free(status);
        }
    }

    g_clear_error(&error);
    nion_external_protocol_prompt_free(prompt);
}

static void on_external_protocol_prompt_chosen(GObject *source,
                                               GAsyncResult *result,
                                               gpointer user_data)
{
    NionExternalProtocolPrompt *prompt = user_data;
    GError *error = NULL;
    gint choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, &error);
    NionTab *tab = prompt && prompt->page
        ? g_object_get_data(G_OBJECT(prompt->page), "nion-tab") : NULL;

    if (!error && choice == 1 && tab && tab->app && !tab->app->shutting_down) {
        nion_set_status(tab->app,
            tab->app->tor_ready
                ? "● TOR CONNECTED — OPENING EXTERNAL APPLICATION (OUTSIDE TOR GUARANTEE)"
                : "○ TOR OFFLINE — OPENING EXTERNAL APPLICATION (OUTSIDE TOR GUARANTEE)");
        g_app_info_launch_default_for_uri_async(prompt->uri, NULL, NULL,
                                                on_external_protocol_launch_finished,
                                                prompt);
        g_clear_error(&error);
        return;
    }

    if (tab && tab->app) {
        nion_set_status(tab->app,
            tab->app->tor_ready
                ? "● TOR CONNECTED — EXTERNAL APPLICATION BLOCKED"
                : "○ TOR OFFLINE — EXTERNAL APPLICATION BLOCKED");
    }
    g_clear_error(&error);
    nion_external_protocol_prompt_free(prompt);
}

void nion_show_external_protocol_prompt(NionTab *tab,
                                               const gchar *uri,
                                               const gchar *scheme)
{
    if (!tab || !tab->app || !tab->page || !uri || !*uri || !scheme || !*scheme)
        return;
    if (tab->app->external_protocol_prompt_open) {
        nion_set_status(tab->app, tab->app->tor_ready
            ? "● TOR CONNECTED — EXTERNAL APPLICATION REQUEST ALREADY PENDING"
            : "○ TOR OFFLINE — EXTERNAL APPLICATION REQUEST ALREADY PENDING");
        return;
    }
    tab->app->external_protocol_prompt_open = TRUE;

    gchar *preview = nion_external_protocol_preview(uri);
    gchar *message = g_strdup_printf("Open an external application for %s:?", scheme);
    gchar *detail = g_strdup_printf(
        "This action leaves NiOn. The external application is not controlled by NiOn and may access the network without Tor.\n\nTarget: %s",
        preview);

    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", message);
    gtk_alert_dialog_set_detail(dialog, detail);
    const char *buttons[] = { "Cancel", "Open Anyway", NULL };
    gtk_alert_dialog_set_buttons(dialog, buttons);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_set_default_button(dialog, 0);
    gtk_alert_dialog_set_modal(dialog, TRUE);

    NionExternalProtocolPrompt *prompt = g_new0(NionExternalProtocolPrompt, 1);
    prompt->page = g_object_ref(tab->page);
    prompt->uri = g_strdup(uri);
    prompt->scheme = g_strdup(scheme);

    gtk_alert_dialog_choose(dialog, GTK_WINDOW(tab->app->window), NULL,
                            on_external_protocol_prompt_chosen, prompt);
    g_object_unref(dialog);
    g_free(detail);
    g_free(message);
    g_free(preview);
}

static const gchar *nion_search_template(const NionApp *app)
{
    const gchar *engine = (app && app->search_engine) ? app->search_engine : "duckduckgo";
    if (g_str_equal(engine, "brave"))
        return "https://search.brave.com/search?q=%s";
    if (g_str_equal(engine, "startpage"))
        return "https://www.startpage.com/sp/search?query=%s";
    return "https://duckduckgo.com/?q=%s";
}

static gchar *nion_resolve_address(NionApp *app, const gchar *input, gchar **message)
{
    if (message)
        *message = NULL;

    if (!input)
        return NULL;

    gchar *text = g_strdup(input);
    g_strstrip(text);

    if (!*text)
        return text;

    if (g_str_has_prefix(text, "about:")) {
        if (g_str_equal(text, "about:blank"))
            return text;

        if (message)
            *message = g_strdup("Only about:blank is supported as an internal about: address.");
        g_free(text);
        return NULL;
    }

    if (nion_string_has_scheme(text)) {
        if (!(g_ascii_strncasecmp(text, "http://", 7) == 0 ||
              g_ascii_strncasecmp(text, "https://", 8) == 0)) {
            if (message)
                *message = g_strdup("Unsupported URL scheme. NiOn only opens HTTP and HTTPS websites.");
            g_free(text);
            return NULL;
        }

        gchar *validation = NULL;
        if (!nion_validate_uri(text, &validation)) {
            if (message)
                *message = validation;
            else
                g_free(validation);
            g_free(text);
            return NULL;
        }
        return text;
    }

    gboolean contains_space = strpbrk(text, " \t\r\n") != NULL;
    gboolean hostish = FALSE;
    gboolean onion_host = FALSE;

    if (!contains_space) {
        /* Parse a no-scheme candidate to inspect the actual host. This avoids
         * treating '.onion' in a path/query as an onion hostname and makes
         * inputs like linux/appimage fall through to search. */
        gchar *candidate = g_strdup_printf("https://%s", text);
        GError *candidate_error = NULL;
        GUri *parsed = g_uri_parse(candidate, G_URI_FLAGS_PARSE_RELAXED, &candidate_error);
        if (parsed) {
            const gchar *host = g_uri_get_host(parsed);
            if (host && *host) {
                onion_host = nion_host_is_onion(host);
                hostish = onion_host || strchr(host, '.') != NULL ||
                           g_ascii_strcasecmp(host, "localhost") == 0;
            }
            g_uri_unref(parsed);
        }
        g_clear_error(&candidate_error);
        g_free(candidate);
    }

    if (hostish) {
        gchar *uri = g_strdup_printf("%s%s", onion_host ? "http://" : "https://", text);
        gchar *validation = NULL;
        if (!nion_validate_uri(uri, &validation)) {
            if (message)
                *message = validation;
            else
                g_free(validation);
            g_free(uri);
            g_free(text);
            return NULL;
        }
        g_free(text);
        return uri;
    }

    gchar *escaped = g_uri_escape_string(text, NULL, TRUE);
    gchar *uri = g_strdup_printf(nion_search_template(app), escaped ? escaped : "");
    g_free(escaped);
    g_free(text);
    return uri;
}

gchar *nion_tab_fallback_title(NionTab *tab)
{
    if (tab->home_page)
        return g_strdup("NiOn");
    if (tab->error_page)
        return g_strdup("Error");

    const gchar *uri = webkit_web_view_get_uri(tab->web_view);
    if ((!uri || !*uri) && tab->restore_uri && *tab->restore_uri)
        uri = tab->restore_uri;
    if (!uri || !*uri)
        return g_strdup("New Tab");

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return g_strdup("New Tab");
    }

    const gchar *host = g_uri_get_host(parsed);
    gchar *title = g_strdup((host && *host) ? host : "New Tab");
    g_uri_unref(parsed);
    return title;
}

static gchar *nion_home_html(NionApp *app)
{
    gchar *state = NULL;
    gchar *detail = NULL;
    const gchar *state_class = "connecting";
    const gchar *state_glyph = "○";

    if (app->tor_ready) {
        state = g_strdup("Tor connected");
        state_class = "connected";
        state_glyph = "●";
        detail = app->is_private
            ? g_strdup("Private browsing is active. Website data is ephemeral and is discarded when this private window closes. NiOn still routes browsing through Tor.")
            : g_strdup("Open a clearnet website, a Tor v3 .onion address, or type a search query. NiOn routes browsing through Tor.");
    } else if (app->tor_failed) {
        state = g_strdup("Tor unavailable");
        state_class = "error";
        state_glyph = "×";
        gchar *escaped = g_markup_escape_text(
            (app->tor_last_log && *app->tor_last_log) ? app->tor_last_log : "Tor stopped unexpectedly.",
            -1);
        detail = g_strdup_printf(
            "Browsing is blocked. Last Tor message:<br><code>%s</code>", escaped);
        g_free(escaped);
    } else {
        /* v2.3.2 (T1-4): say what Tor is doing, not only how far it has got.
         * A bootstrap that sits at 45% for a while is normal; a bootstrap that
         * sits at 45% with no explanation looks like a hang. */
        state = g_strdup_printf("Connecting to Tor — %d%%", app->tor_bootstrap_percent);
        gchar *escaped_phase = app->tor_bootstrap_summary && *app->tor_bootstrap_summary
            ? g_markup_escape_text(app->tor_bootstrap_summary, -1)
            : NULL;
        detail = escaped_phase
            ? g_strdup_printf("Tor is at %d%%: %s.<br>Browsing unlocks automatically when Tor "
                              "reaches 100%% bootstrap. Nothing is sent anywhere until then.",
                              app->tor_bootstrap_percent, escaped_phase)
            : g_strdup("Browsing unlocks automatically when Tor reaches 100% bootstrap. "
                       "Nothing is sent anywhere until then.");
        g_free(escaped_phase);
    }

    /* Privacy-dashboard tiles (v2.1). Discarded reflects live suspended tabs. */
    const gchar *security_label = nion_security_level_label(app->security_level);
    guint active_tabs = (app && app->notebook)
        ? gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook)) : 0;
    guint discarded_tabs = (app && app->notebook)
        ? (guint)nion_count_discarded_tabs(app) : 0;

    /* v2.3.2 (T1-4): a failed bootstrap used to leave the window with no way
     * forward. The retry button is rendered only when Tor has actually failed,
     * so it never invites a second daemon while one is still working. */
    /* v2.3.6 (T2-8): the dashboard is built from what NiOn actually knows, in a
     * GTK-free module, so every figure on the page has a source and anything
     * unmeasured says so instead of showing a plausible number. */
    NionDashFacts dash_facts = { 0 };
    dash_facts.is_private = app->is_private;
    dash_facts.tor_ready = app->tor_ready;
    dash_facts.tor_failed = app->tor_failed;
    dash_facts.tor_bootstrap_percent = app->tor_bootstrap_percent;
    /* tor_socks_port is a number; the dashboard wants the address a user can
     * recognise, so it is formatted here rather than guessed there.
     *
     * v2.3.8: this used to drop the port for private windows. A private window
     * really does browse through the same local proxy (nion_private_sync_from_owner
     * copies tor_socks_port and applies it), so dropping it here made the page
     * contradict itself: the Tor tile said "Connected" while the Network path
     * tile said no proxy was configured because Tor had not started. Whether the
     * address is known is a fact about the app, not about window privacy. */
    gchar *dash_socks = (app->tor_socks_port && !app->tor_failed)
        ? g_strdup_printf("127.0.0.1:%u", (guint)app->tor_socks_port) : NULL;
    dash_facts.tor_socks_port = dash_socks;
    dash_facts.security_level = security_label;
    dash_facts.block_third_party_cookies = app->block_third_party_cookies;
    dash_facts.content_filter_ready = app->content_filter_ready;
    dash_facts.content_filter_failed =
        nion_content_filter_has_failed(app);
    /* A private window holds no site overrides at all, so the count is not
     * merely zero: it does not exist. -1 tells the module the difference. */
    dash_facts.site_overrides = app->is_private
        ? -1
        : (app->site_javascript_disabled ? (gint)g_hash_table_size(app->site_javascript_disabled) : 0)
          + (app->site_javascript_enabled ? (gint)g_hash_table_size(app->site_javascript_enabled) : 0);
    dash_facts.temporary_permissions = app->temporary_permissions
        ? (gint)g_hash_table_size(app->temporary_permissions) : 0;
    dash_facts.history_entries = (app->history && !app->is_private)
        ? app->history->len : 0;
    dash_facts.reading_list_entries = (app->reading_list && !app->is_private)
        ? app->reading_list->len : 0;
    dash_facts.active_tabs = active_tabs;
    dash_facts.suspended_tabs = discarded_tabs;
    /* v2.3.11: measured, not estimated. The sum covers NiOn and the web
     * processes it spawned, so the figure includes what the pages actually cost.
     * A failed reading leaves it 0, and the tile says "Not measured" rather than
     * reassuring the user with a number nobody took. */
    dash_facts.memory_bytes = nion_memory_tree_rss("/proc", (gint)getpid());

    NionDashboard *dashboard = nion_dashboard_build(&dash_facts);
    gchar *dash_summary = nion_dashboard_summary(dashboard);

    GString *dash_html = g_string_new(NULL);
    for (guint i = 0; i < dashboard->count; i++) {
        const NionDashTile *tile = &dashboard->tiles[i];
        gchar *safe_label = g_markup_escape_text(tile->label ? tile->label : "", -1);
        gchar *safe_value = g_markup_escape_text(tile->value ? tile->value : "", -1);
        gchar *safe_detail = g_markup_escape_text(tile->detail ? tile->detail : "", -1);
        g_string_append_printf(dash_html,
                               "<div class='tile%s'><span>%s</span><b>%s</b>"
                               "<i>%s</i></div>",
                               tile->attention ? " attention" : "",
                               safe_label, safe_value, safe_detail);
        g_free(safe_label);
        g_free(safe_value);
        g_free(safe_detail);
    }
    gchar *dash_block = g_string_free(dash_html, FALSE);

    /* Measured, not assumed: the window test reads this line to know the tiles
     * reached the rendered page, because a page built correctly and then dropped
     * by a format-string mistake still leaves the user without a dashboard. */
    if (g_getenv("NION_TAB_DEBUG")) {
        guint attention = 0;
        const gchar *network_path = "";
        for (guint i = 0; i < dashboard->count; i++) {
            if (dashboard->tiles[i].attention)
                attention++;
            /* v2.3.8: the window test needs to assert the text a private window
             * shows for its route, not just how many tiles were drawn. */
            if (g_strcmp0(dashboard->tiles[i].label, "Network path") == 0)
                network_path = dashboard->tiles[i].value ? dashboard->tiles[i].value : "";
        }
        g_printerr("home-dashboard tiles=%u attention=%u network-path=[%s] summary=[%s]\n",
                   dashboard->count, attention, network_path, dash_summary);
    }

    gchar *retry_block = app->tor_failed
        ? g_strdup("<a class='identity' href='nion://retry-tor/'>"
                   "<span class='ic'>↻</span>Try Tor again</a>")
        : g_strdup("");

    gchar *html = g_strdup_printf(
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<meta name='color-scheme' content='light dark'>"
        "<title>NiOn</title>"
        "<style>"
        ":root{color-scheme:light dark;--bg:#f5f5f5;--card:#fff;--fg:#171717;--muted:#666;"
        "--border:#d9d9d9;--soft:#ededed}"
        "@media(prefers-color-scheme:dark){:root{--bg:#101010;--card:#181818;--fg:#eee;"
        "--muted:#aaa;--border:#333;--soft:#222}}"
        "*{box-sizing:border-box}html,body{height:100%%;margin:0;font-family:system-ui,sans-serif}"
        "body{display:grid;place-items:center;background:var(--bg);color:var(--fg);padding:24px}"
        "main{width:min(620px,100%%);text-align:center}"
        ".brand{display:flex;align-items:center;justify-content:center;gap:14px;margin-bottom:24px}"
        ".mark{width:54px;height:54px;border:3px solid currentColor;border-radius:16px;display:grid;"
        "place-items:center;font-size:25px;font-weight:800;letter-spacing:-.08em}"
        ".name{text-align:left}.name h1{font-size:2.25rem;line-height:1;margin:0}.name p{margin:.35rem 0 0;color:var(--muted)}"
        ".status{border:1px solid var(--border);background:var(--card);border-radius:14px;padding:18px;text-align:left}"
        ".status-line{display:flex;gap:10px;align-items:center;font-weight:700}.dot{font-size:1.15rem}"
        ".status.connected .dot{color:#258a46}.status.error .dot{color:#ba3a3a}"
        ".status p{margin:.75rem 0 0;line-height:1.55;color:var(--muted)}"
        "code{overflow-wrap:anywhere;background:var(--soft);padding:.2rem .4rem;border-radius:5px;color:var(--fg)}"
        ".shortcuts{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-top:14px}"
        ".shortcut{border:1px solid var(--border);border-radius:10px;padding:11px;background:var(--card);color:var(--muted);font-size:.86rem}"
        ".dash{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-top:14px}"
        ".tile{border:1px solid var(--border);border-radius:10px;padding:12px 13px;background:var(--card);text-align:left}"
        ".tile span{display:block;font-size:.68rem;letter-spacing:.09em;text-transform:uppercase;color:var(--muted);margin-bottom:4px;font-weight:700}"
        ".tile b{font-size:1.02rem;color:var(--fg)}"
        ".tile i{display:block;margin-top:5px;font-style:normal;font-size:.76rem;color:var(--muted);line-height:1.35}"
        ".tile.attention{border-color:#c0392b}"
        ".dash-summary{margin:14px 0 8px;font-size:.82rem;color:var(--muted)}"
        ".identity{display:flex;align-items:center;justify-content:center;gap:9px;margin-top:12px;"
        "border:1px solid var(--border);border-radius:10px;padding:13px;background:var(--card);"
        "color:var(--fg);font-weight:800;text-decoration:none;font-size:.95rem;letter-spacing:.01em}"
        ".identity:hover{border-color:var(--muted)}.identity .ic{font-size:1.2rem;line-height:0}"
        "kbd{font:inherit;font-weight:700;color:var(--fg)}footer{margin-top:18px;color:var(--muted);font-size:.78rem}"
        "@media(max-width:560px){body{padding:16px}.brand{justify-content:flex-start}.shortcuts,.dash{grid-template-columns:1fr}.name h1{font-size:1.9rem}}"
        "</style></head><body><main>"
        "<div class='brand'><div class='mark'>N</div><div class='name'><h1>NiOn</h1>"
        "<p>Minimal Onion · browser over Tor</p></div></div>"
        "<section class='status %s'><div class='status-line'><span class='dot'>%s</span><span>%s</span></div>"
        "<p>%s</p></section>"
        "<p class='dash-summary'>%s</p>"
        "<div class='dash'>%s</div>"
        "%s"
        "<a class='identity' href='nion://new-identity/'><span class='ic'>↻</span>New Identity</a>"
        "<div class='shortcuts'><div class='shortcut'><kbd>Ctrl+L</kbd><br>Focus address</div>"
        "<div class='shortcut'><kbd>Ctrl+T</kbd><br>New tab</div>"
        "<div class='shortcut'><kbd>Ctrl+Tab</kbd><br>Next tab</div></div>"
        "<footer>NiOn %s · Open websites. Open onions. Everything through Tor.</footer>"
        "</main></body></html>",
        state_class, state_glyph, state, detail, retry_block,
        dash_summary, dash_block, NION_VERSION);

    g_free(state);
    g_free(detail);
    g_free(retry_block);
    g_free(dash_socks);
    g_free(dash_summary);
    g_free(dash_block);
    nion_dashboard_free(dashboard);
    return html;
}

static gchar *nion_error_html(const gchar *category,
                              const gchar *heading,
                              const gchar *detail,
                              const gchar *uri)
{
    gchar *safe_category = g_markup_escape_text(category ? category : "Browsing error", -1);
    gchar *safe_heading = g_markup_escape_text(heading ? heading : "Page could not be loaded", -1);
    gchar *safe_detail = g_markup_escape_text(detail ? detail : "Unknown error", -1);
    gchar *safe_uri = g_markup_escape_text(uri ? uri : "", -1);

    /* v2.3.2 (T1-4): when Tor itself is the reason the page did not load,
     * "reload" is useless advice: the request would fail for the same reason.
     * Offer the one action that can actually change the outcome. */
    gboolean tor_failure = category && g_str_equal(category, "Tor error");
    gchar *retry_block = tor_failure
        ? g_strdup("<a class='retry' href='nion://retry-tor/'>Try Tor again</a>")
        : g_strdup("");

    gchar *html = g_strdup_printf(
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<meta name='color-scheme' content='light dark'>"
        "<title>%s — NiOn</title>"
        "<style>"
        ":root{color-scheme:light dark;--bg:#f5f5f5;--card:#fff;--fg:#171717;--muted:#666;--border:#d9d9d9;--soft:#ededed}"
        "@media(prefers-color-scheme:dark){:root{--bg:#101010;--card:#181818;--fg:#eee;--muted:#aaa;--border:#333;--soft:#222}}"
        "*{box-sizing:border-box}html,body{height:100%%;margin:0;font-family:system-ui,sans-serif}"
        "body{display:grid;place-items:center;background:var(--bg);color:var(--fg);padding:24px}"
        "main{width:min(680px,100%%);border:1px solid var(--border);background:var(--card);border-radius:14px;padding:24px}"
        ".tag{text-transform:uppercase;letter-spacing:.08em;font-size:.72rem;color:var(--muted);font-weight:700}"
        "h1{font-size:1.8rem;margin:.55rem 0 1rem}p{line-height:1.6;color:var(--muted)}"
        "code{display:block;overflow-wrap:anywhere;padding:.65rem .75rem;border-radius:8px;background:var(--soft);color:var(--fg)}"
        ".hint{margin:1.3rem 0 0;padding-top:1rem;border-top:1px solid var(--border);font-size:.9rem}"
        ".retry{display:inline-block;margin-top:1.1rem;padding:.6rem 1rem;border-radius:8px;"
        "background:var(--soft);color:var(--fg);font-weight:700;text-decoration:none}"
        "</style></head><body><main>"
        "<div class='tag'>%s</div><h1>%s</h1>"
        "<p><code>%s</code></p><p>%s</p>"
        "%s"
        "<p class='hint'>Reload to try again, or edit the address above.</p>"
        "</main></body></html>",
        safe_heading, safe_category, safe_heading, safe_uri, safe_detail,
        retry_block);

    g_free(retry_block);

    g_free(safe_category);
    g_free(safe_heading);
    g_free(safe_detail);
    g_free(safe_uri);
    return html;
}

void nion_clear_retry(NionTab *tab)
{
    if (tab->retry_source_id) {
        g_source_remove(tab->retry_source_id);
        tab->retry_source_id = 0;
    }
    g_clear_pointer(&tab->retry_uri, g_free);
}

void nion_prepare_normal_navigation(NionTab *tab)
{
    nion_clear_retry(tab);
    g_clear_object(&tab->home_return_item);
    tab->web_process_terminated = FALSE;
    g_clear_pointer(&tab->web_process_uri, g_free);
    tab->home_page = FALSE;
    tab->error_page = FALSE;
    tab->load_failed = FALSE;
    tab->connection_committed = FALSE;
    tab->mixed_content_displayed = FALSE;
    tab->mixed_content_run = FALSE;
    tab->mixed_content_other = FALSE;
    tab->onion_cancel_retries = 0;
    g_clear_pointer(&tab->display_uri_override, g_free);
}

void nion_show_error_page(NionTab *tab,
                                 const gchar *category,
                                 const gchar *heading,
                                 const gchar *detail,
                                 const gchar *failing_uri,
                                 gboolean preserve_failing_uri)
{
    gchar *html = nion_error_html(category, heading, detail, failing_uri);

    tab->home_page = FALSE;
    tab->error_page = TRUE;
    tab->load_failed = TRUE;
    tab->connection_committed = FALSE;
    tab->mixed_content_displayed = FALSE;
    tab->mixed_content_run = FALSE;
    tab->mixed_content_other = FALSE;

    if (!preserve_failing_uri) {
        g_free(tab->display_uri_override);
        tab->display_uri_override = g_strdup(failing_uri ? failing_uri : "");
    }

    const gchar *content_uri = preserve_failing_uri && failing_uri && *failing_uri
        ? failing_uri
        : "about:blank";
    webkit_web_view_set_zoom_level(tab->web_view, 1.0);
    webkit_web_view_load_alternate_html(tab->web_view, html, content_uri, NULL);
    g_free(html);
}

void nion_load_home(NionTab *tab)
{
    nion_clear_retry(tab);
    g_clear_pointer(&tab->display_uri_override, g_free);
    tab->home_page = TRUE;
    tab->error_page = FALSE;
    tab->load_failed = FALSE;
    tab->connection_committed = FALSE;
    tab->mixed_content_displayed = FALSE;
    tab->mixed_content_run = FALSE;
    tab->mixed_content_other = FALSE;
    tab->onion_cancel_retries = 0;

    gchar *html = nion_home_html(tab->app);
    WebKitSettings *settings = webkit_web_view_get_settings(tab->web_view);
    if (settings)
        webkit_settings_set_enable_javascript(settings, TRUE);
    webkit_web_view_set_zoom_level(tab->web_view, 1.0);
    webkit_web_view_load_html(tab->web_view, html, "about:blank");
    g_free(html);
}

void nion_reload_crashed_tab(NionTab *tab)
{
    if (!tab || !tab->web_process_terminated)
        return;

    gchar *uri = g_strdup(tab->web_process_uri);
    NionApp *app = tab->app;

    if (uri && *uri && (!app || !app->tor_ready)) {
        if (app)
            nion_set_status(app, "○ TOR OFFLINE — CRASHED TAB RELOAD BLOCKED");
        g_free(uri);
        return;
    }

    nion_prepare_normal_navigation(tab);
    if (uri && *uri) {
        nion_set_status(app, "● TOR CONNECTED — RELOADING CRASHED TAB");
        webkit_web_view_load_uri(tab->web_view, uri);
    } else {
        nion_load_home(tab);
    }
    g_free(uri);
    if (app)
        nion_update_controls(app);
}

/* v2.3.12: the keyboard reference.
 *
 * GtkShortcutsWindow would be the obvious choice, and it is what the headers
 * still advertise. It is not usable: GTK 4.10 deprecated its constructors and
 * this GTK (4.14) ships only the type and container symbols, so linking
 * gtk_shortcuts_window_new fails outright. Rather than depend on a removed API
 * or force a newer GTK, the window is built from plain widgets, and GtkShortcutLabel
 * renders each key, so the platform's own key names and layout are still used.
 *
 * The keystrokes are read back from the application at build time instead of
 * being copied into the table: if an action is rebound, this window follows
 * without being edited, and a row can never advertise a key that does nothing. */
void nion_show_shortcuts_window(NionApp *app)
{
    if (!app || !app->window || !app->application)
        return;

    if (app->shortcuts_window) {
        gtk_window_present(GTK_WINDOW(app->shortcuts_window));
        return;
    }

    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), "Keyboard Shortcuts");
    gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(win), 620, 720);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
    gtk_widget_set_margin_top(content, 20);
    gtk_widget_set_margin_bottom(content, 20);
    gtk_widget_set_margin_start(content, 20);
    gtk_widget_set_margin_end(content, 20);

    guint rows_drawn = 0;

    for (guint s = 0; s < nion_shortcuts_section_count(); s++) {
        const gchar *section_name = nion_shortcuts_section(s);

        GtkWidget *header = gtk_label_new(section_name);
        gtk_widget_add_css_class(header, "heading");
        gtk_widget_set_halign(header, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(content), header);

        GtkWidget *grid = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
        gtk_grid_set_column_spacing(GTK_GRID(grid), 24);
        gint row = 0;

        for (guint i = 0; i < nion_shortcuts_count(); i++) {
            const NionShortcutEntry *entry = nion_shortcuts_entry(i);
            if (!entry || g_strcmp0(entry->section, section_name) != 0)
                continue;

            gchar **accels = gtk_application_get_accels_for_action(
                app->application, entry->action);
            if (!accels || !accels[0]) {
                /* The table test refuses this state, so reaching it means the
                 * window would otherwise show a row with no key. Skip the row and
                 * say so in the log rather than drawing a lie. */
                g_printerr("shortcuts-window missing-accelerator action=%s\n",
                           entry->action);
                g_strfreev(accels);
                continue;
            }

            GtkWidget *title = gtk_label_new(entry->title);
            gtk_widget_set_halign(title, GTK_ALIGN_START);
            gtk_widget_set_hexpand(title, TRUE);

            GtkWidget *keys = gtk_shortcut_label_new(accels[0]);
            gtk_widget_set_halign(keys, GTK_ALIGN_END);

            gtk_grid_attach(GTK_GRID(grid), title, 0, row, 1, 1);
            gtk_grid_attach(GTK_GRID(grid), keys, 1, row, 1, 1);
            row++;
            rows_drawn++;
            g_strfreev(accels);
        }

        if (row > 0)
            gtk_box_append(GTK_BOX(content), grid);
    }

    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), content);
    gtk_window_set_child(GTK_WINDOW(win), scroller);

    /* Keep the pointer, and forget it when the window goes: the next open then
     * rebuilds rather than presenting a destroyed widget. */
    app->shortcuts_window = win;
    g_signal_connect_swapped(win, "destroy",
                             G_CALLBACK(g_nullify_pointer), &app->shortcuts_window);

    if (g_getenv("NION_TAB_DEBUG"))
        g_printerr("shortcuts-window rows=%u sections=%u\n",
                   rows_drawn, nion_shortcuts_section_count());

    gtk_window_present(GTK_WINDOW(win));
}

void nion_refresh_home_pages(NionApp *app)
{
    if (!app->notebook)
        return;

    gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook));
    for (gint i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->notebook), i);
        NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;
        if (tab && tab->home_page)
            nion_load_home(tab);
    }
}

void nion_stop_all_web_activity(NionApp *app)
{
    if (!app || !app->notebook)
        return;

    gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook));
    for (gint i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->notebook), i);
        NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;
        if (!tab)
            continue;

        nion_clear_retry(tab);
        webkit_web_view_stop_loading(tab->web_view);
        webkit_web_view_set_camera_capture_state(
            tab->web_view, WEBKIT_MEDIA_CAPTURE_STATE_NONE);
        webkit_web_view_set_microphone_capture_state(
            tab->web_view, WEBKIT_MEDIA_CAPTURE_STATE_NONE);
    }

    /* Temporary permission grants are meaningful only while this window is
     * online through its Tor-backed session. Drop them on fail-closed so a
     * stale permission cannot silently survive a Tor failure/recovery. */
    if (app->temporary_permissions)
        g_hash_table_remove_all(app->temporary_permissions);
}

void nion_load_uri(NionTab *tab, const gchar *uri)
{
    if (!tab || !uri || !*uri)
        return;

    nion_prepare_normal_navigation(tab);
    nion_apply_site_javascript(tab, uri);
    webkit_web_view_load_uri(tab->web_view, uri);
}

static void nion_go_to_address(NionApp *app)
{
    if (!app->tor_ready) {
        nion_set_status(app, "○ TOR NOT READY — request blocked");
        return;
    }

    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;

    const gchar *raw = gtk_editable_get_text(GTK_EDITABLE(app->address));
    gchar *message = NULL;
    gchar *uri = nion_resolve_address(app, raw, &message);

    if (!uri || !*uri) {
        if (message && *message) {
            nion_show_error_page(tab,
                                 "Address error",
                                 "NiOn cannot open this address",
                                 message,
                                 raw,
                                 FALSE);
            nion_set_status(app, "● TOR CONNECTED — ADDRESS ERROR");
        }
        g_free(message);
        g_free(uri);
        nion_update_controls(app);
        return;
    }

    nion_load_uri(tab, uri);
    g_free(message);
    g_free(uri);
}

static void on_address_activate(GtkEntry *entry, gpointer user_data)
{
    (void)entry;
    nion_go_to_address(user_data);
}

/* Every code path that writes the address bar goes through here instead of
 * calling gtk_editable_set_text() directly. The flag suppresses the "changed"
 * handler while the text is replaced, and the list is dismissed explicitly:
 * switching tabs, or a page finishing a load, must not look like the user
 * typing a query. */
void nion_set_address_text(NionApp *app, const gchar *text)
{
    if (!app || !app->address)
        return;

    app->address_updating = TRUE;
    gtk_editable_set_text(GTK_EDITABLE(app->address), text ? text : "");
    app->address_updating = FALSE;
    nion_autocomplete_hide(app);
}

/* ---------------------------------------------------------------- *
 * Address bar autocomplete (v2.3.1, roadmap T1-2)
 *
 * Candidates come from three local places only: the history store, the
 * bookmark list, and the tabs that are open right now. The ranking rules live
 * in src/autocomplete.c as a GTK-free model so they can be tested directly.
 *
 * The list is a GtkListBox inside a GtkRevealer rather than a GtkPopover:
 * overlaying a popover on an accelerated WebKitGTK view flickers on
 * lightweight X11 window managers (see the Site Information comment above).
 * The trade-off is that the page is pushed down while the list is open.
 * ---------------------------------------------------------------- */

static void
nion_autocomplete_clear_rows(NionApp *app)
{
    if (!app || !app->autocomplete_list)
        return;

    GtkWidget *row = gtk_widget_get_first_child(app->autocomplete_list);
    while (row) {
        GtkWidget *next = gtk_widget_get_next_sibling(row);
        gtk_list_box_remove(GTK_LIST_BOX(app->autocomplete_list), row);
        row = next;
    }
}

static void
nion_autocomplete_hide(NionApp *app)
{
    if (!app || !app->autocomplete_revealer)
        return;
    gtk_revealer_set_reveal_child(GTK_REVEALER(app->autocomplete_revealer), FALSE);
}

/* The tabs open in this window only. A Private Window is a separate NionApp
 * with its own notebook, so it can never list the normal window's tabs; it
 * shares the bookmark list with the normal window by design (see the leak
 * audit), and has no history store at all. */
static GPtrArray *
nion_autocomplete_open_tabs(NionApp *app)
{
    GPtrArray *extra = g_ptr_array_new_with_free_func(nion_autocomplete_item_free);
    if (!app || !app->notebook)
        return extra;

    const gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook));
    for (gint i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->notebook), i);
        NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;
        if (!tab || !tab->web_view || tab->home_page)
            continue;

        const gchar *uri = webkit_web_view_get_uri(tab->web_view);
        if (!uri || !*uri || g_str_equal(uri, "about:blank"))
            continue;
        const gchar *title = webkit_web_view_get_title(tab->web_view);
        g_ptr_array_add(extra,
                        nion_autocomplete_item_new(uri, title, NION_AUTOCOMPLETE_TAB, 0));
    }

    return extra;
}

static const gchar *
nion_autocomplete_source_label(NionAutocompleteSource source)
{
    switch (source) {
    case NION_AUTOCOMPLETE_TAB:
        return "TAB";
    case NION_AUTOCOMPLETE_BOOKMARK:
        return "BOOKMARK";
    case NION_AUTOCOMPLETE_HISTORY:
    default:
        return "HISTORY";
    }
}

static GtkWidget *
nion_autocomplete_build_row(NionAutocompleteItem *item)
{
    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *stack = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *title = gtk_label_new(item->title && *item->title ? item->title : item->uri);
    GtkWidget *address = gtk_label_new(item->uri);
    GtkWidget *source = gtk_label_new(nion_autocomplete_source_label(item->source));

    gtk_widget_set_margin_start(line, 8);
    gtk_widget_set_margin_end(line, 8);
    gtk_widget_set_margin_top(line, 4);
    gtk_widget_set_margin_bottom(line, 4);

    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(address), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(address), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class(address, "nion-muted");
    gtk_widget_add_css_class(source, "nion-muted");
    gtk_widget_set_valign(source, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(stack, TRUE);

    gtk_box_append(GTK_BOX(stack), title);
    gtk_box_append(GTK_BOX(stack), address);
    gtk_box_append(GTK_BOX(line), stack);
    gtk_box_append(GTK_BOX(line), source);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), line);

    /* The row keeps its own copy of the URI: the item it was built from is
     * freed as soon as the suggestion set is released. */
    g_object_set_data_full(G_OBJECT(row), "nion-uri", g_strdup(item->uri), g_free);
    gtk_widget_set_tooltip_text(row, item->uri);
    return row;
}

/* Rebuild the list for whatever is in the address bar right now. */
static void
nion_autocomplete_refresh(NionApp *app)
{
    if (!app || !app->autocomplete_list || !app->address) {
        return;
    }

    /* Never suggest while the bar is being filled from code, and never while
     * Tor is down: the address bar is insensitive then, and a list of links
     * that cannot be opened would only invite a failed request. */
    if (app->address_updating || !app->tor_ready) {
        nion_autocomplete_hide(app);
        return;
    }

    const gchar *text = gtk_editable_get_text(GTK_EDITABLE(app->address));
    GPtrArray *extra = nion_autocomplete_open_tabs(app);
    GPtrArray *matches = nion_autocomplete_suggest(app, extra, text,
                                                   NION_AUTOCOMPLETE_MAX_RESULTS);
    g_ptr_array_unref(extra);

    nion_autocomplete_clear_rows(app);
    for (guint i = 0; i < matches->len; i++) {
        NionAutocompleteItem *item = g_ptr_array_index(matches, i);
        gtk_list_box_append(GTK_LIST_BOX(app->autocomplete_list),
                            nion_autocomplete_build_row(item));
    }
    gboolean any = gtk_widget_get_first_child(app->autocomplete_list) != NULL;
    g_ptr_array_unref(matches);

    {
        GtkListBoxRow *first =
            gtk_list_box_get_row_at_index(GTK_LIST_BOX(app->autocomplete_list), 0);
        if (first)
            gtk_list_box_select_row(GTK_LIST_BOX(app->autocomplete_list), first);
    }

    gtk_revealer_set_reveal_child(GTK_REVEALER(app->autocomplete_revealer), any);
}

/* Activating a row replaces the query with the full address and navigates
 * through the same gate a typed address takes. */
static void
on_autocomplete_row_activated(GtkListBox *list, GtkListBoxRow *row, gpointer user_data)
{
    (void)list;
    NionApp *app = user_data;
    if (!app || !row)
        return;

    const gchar *uri = g_object_get_data(G_OBJECT(row), "nion-uri");
    if (!uri || !*uri)
        return;

    nion_set_address_text(app, uri);
    gtk_widget_grab_focus(app->address);
    nion_go_to_address(app);
}

static void on_autocomplete_entry_changed(GtkEditable *editable, gpointer user_data)
{
    (void)editable;
    nion_autocomplete_refresh(user_data);
}

static gboolean
on_autocomplete_address_key(GtkEventControllerKey *controller, guint keyval,
                            guint keycode, GdkModifierType state, gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    NionApp *app = user_data;
    if (!app || !app->autocomplete_revealer)
        return FALSE;

    gboolean open = gtk_revealer_get_reveal_child(GTK_REVEALER(app->autocomplete_revealer));
    if (!open)
        return FALSE;

    if (keyval == GDK_KEY_Down) {
        GtkListBoxRow *row =
            gtk_list_box_get_row_at_index(GTK_LIST_BOX(app->autocomplete_list), 0);
        if (!row)
            return FALSE;
        gtk_list_box_select_row(GTK_LIST_BOX(app->autocomplete_list), row);
        gtk_widget_grab_focus(app->autocomplete_list);
        return TRUE;
    }
    if (keyval == GDK_KEY_Escape) {
        nion_autocomplete_hide(app);
        return TRUE;
    }
    if (keyval == GDK_KEY_Tab) {
        /* Leaving the bar by keyboard closes the list. Focus is not watched
         * otherwise, so this is the one keyboard exit that has to be handled
         * explicitly; the handler returns FALSE so Tab still moves focus. */
        nion_autocomplete_hide(app);
        return FALSE;
    }
    return FALSE;
}

static gboolean
on_autocomplete_list_key(GtkEventControllerKey *controller, guint keyval,
                         guint keycode, GdkModifierType state, gpointer user_data)
{
    (void)controller;
    (void)keycode;
    (void)state;
    NionApp *app = user_data;
    if (!app)
        return FALSE;

    if (keyval == GDK_KEY_Escape) {
        nion_autocomplete_hide(app);
        gtk_widget_grab_focus(app->address);
        return TRUE;
    }
    if (keyval == GDK_KEY_Up) {
        GtkListBoxRow *selected =
            gtk_list_box_get_selected_row(GTK_LIST_BOX(app->autocomplete_list));
        GtkListBoxRow *first =
            gtk_list_box_get_row_at_index(GTK_LIST_BOX(app->autocomplete_list), 0);
        /* Leaving the list upward returns to the bar, the way every address
         * bar behaves. */
        if (!selected || selected == first) {
            gtk_widget_grab_focus(app->address);
            return TRUE;
        }
    }
    return FALSE;
}

/* Clicking the page dismisses the list. This is done on the notebook rather
 * than by watching focus: focus order between the entry, the rows and the
 * page is not something this machine can verify visually, so the dismissal is
 * tied to an event whose meaning is unambiguous. */
static void
on_autocomplete_page_click(GtkGestureClick *gesture, gint n_press, gdouble x, gdouble y,
                           gpointer user_data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    nion_autocomplete_hide(user_data);
}

static gboolean nion_tab_can_go_back(NionTab *tab)
{
    if (!tab)
        return FALSE;
    if (tab->home_page && tab->home_return_item)
        return TRUE;
    return webkit_web_view_can_go_back(tab->web_view);
}

static void nion_go_back(NionApp *app)
{
    NionTab *tab = nion_current_tab(app);
    if (!tab || !app->tor_ready || !nion_tab_can_go_back(tab))
        return;

    if (tab->home_page && tab->home_return_item) {
        WebKitBackForwardListItem *target = g_object_ref(tab->home_return_item);
        nion_prepare_normal_navigation(tab);
        webkit_web_view_go_to_back_forward_list_item(tab->web_view, target);
        g_object_unref(target);
        return;
    }

    nion_prepare_normal_navigation(tab);
    webkit_web_view_go_back(tab->web_view);
}

static void on_back_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    nion_go_back(user_data);
}

static void on_forward_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab && app->tor_ready) {
        nion_prepare_normal_navigation(tab);
        webkit_web_view_go_forward(tab->web_view);
    }
}

static void on_reload_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab && app->tor_ready) {
        if (tab->web_process_terminated) {
            nion_reload_crashed_tab(tab);
            return;
        }
        nion_clear_retry(tab);
        tab->load_failed = FALSE;
        tab->error_page = FALSE;
        g_clear_pointer(&tab->display_uri_override, g_free);
        webkit_web_view_reload(tab->web_view);
    }
}

static void on_home_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;

    if (!tab->home_page) {
        WebKitBackForwardList *history = webkit_web_view_get_back_forward_list(tab->web_view);
        WebKitBackForwardListItem *current = history
            ? webkit_back_forward_list_get_current_item(history)
            : NULL;
        g_set_object(&tab->home_return_item, current);
    }

    nion_clear_retry(tab);
    nion_load_home(tab);
    nion_update_controls(app);
    nion_schedule_session_save(app);
}

void nion_update_window_title(NionApp *app, NionTab *tab)
{
    if (!tab) {
        gtk_window_set_title(GTK_WINDOW(app->window), app->is_private ? "NiOn — Private" : "NiOn");
        return;
    }

    const gchar *title = webkit_web_view_get_title(tab->web_view);
    gchar *fallback = NULL;
    if (!title || !*title) {
        fallback = nion_tab_fallback_title(tab);
        title = fallback;
    }

    if (g_str_equal(title, "NiOn")) {
        gtk_window_set_title(GTK_WINDOW(app->window), app->is_private ? "NiOn — Private" : "NiOn");
    } else {
        gchar *window_title = g_strdup_printf(app->is_private ? "%s — NiOn Private" : "%s — NiOn", title);
        gtk_window_set_title(GTK_WINDOW(app->window), window_title);
        g_free(window_title);
    }
    g_free(fallback);
}

void nion_update_progress(NionApp *app, NionTab *tab)
{
    if (app->window && gtk_window_is_fullscreen(GTK_WINDOW(app->window))) {
        gtk_widget_set_visible(app->progress_bar, FALSE);
        return;
    }

    if (!tab || tab->home_page || tab->error_page || !webkit_web_view_is_loading(tab->web_view)) {
        gtk_widget_set_visible(app->progress_bar, FALSE);
        return;
    }

    gdouble progress = webkit_web_view_get_estimated_load_progress(tab->web_view);
    if (progress < 0.0)
        progress = 0.0;
    if (progress > 1.0)
        progress = 1.0;

    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app->progress_bar), progress);
    gtk_widget_set_visible(app->progress_bar, TRUE);
}

/* v2.3.5 (T2-7): an international or encoded address says so in the address bar
 * itself, not only inside the site information panel. A homograph warning that
 * needs a panel opened first is a warning most people never see.
 *
 * A plain ASCII host clears everything here, so ordinary browsing looks exactly
 * as it did before this feature. */
void nion_update_idn_notice(NionApp *app)
{
    if (!app || !app->address || !app->idn_banner)
        return;

    gtk_widget_remove_css_class(app->address, "nion-idn-notice");
    gtk_widget_remove_css_class(app->address, "nion-idn-suspicious");
    gtk_widget_set_tooltip_text(app->address, NULL);
    /* v2.3.14: the banner is cleared here, with the other marks, and not only
     * where a verdict happens to be produced. Every early return below therefore
     * leaves the window as clean as a plain host does; otherwise the sentence
     * would outlive the address that earned it and describe some other site. */
    gtk_label_set_text(GTK_LABEL(app->idn_banner), "");
    gtk_widget_set_visible(app->idn_banner, FALSE);

    /* Read the address bar, not the loaded page. The address bar is what the
     * user is being asked to trust, and it is still there when the page fails to
     * load or is blocked, which is exactly when a homograph matters most: an
     * attacker does not need their page to render for the name to be believed. */
    const gchar *text = gtk_editable_get_text(GTK_EDITABLE(app->address));
    if (!text || !*text)
        return;

    gchar *host = nion_idn_host_from_uri(text);
    if (!host) {
        return;
    }

    /* Only names that can be an international one are reported: a bare word in
     * the address bar is a search query, not a host. */
    if (!nion_idn_has_non_ascii(host) && strchr(host, '.') == NULL) {
        g_free(host);
        return;
    }

    NionIdnVerdict *idn = nion_idn_inspect(host);

    /* v2.3.14: the sentence is the part that gets seen. The border and the
     * tooltip stay, but a warning that needs the pointer to rest on the address
     * bar is not there at the moment someone decides to type a password. The
     * wording lives in src/idn-banner.c, where it can be tested without a
     * display. */
    gchar *banner = nion_idn_banner_text(idn);
    const gchar *banner_style = nion_idn_banner_style(idn);
    gtk_label_set_text(GTK_LABEL(app->idn_banner), banner ? banner : "");
    gtk_widget_remove_css_class(app->idn_banner, "nion-idn-banner-suspicious");
    gtk_widget_remove_css_class(app->idn_banner, "nion-idn-banner-info");
    if (banner_style) {
        gtk_widget_add_css_class(app->idn_banner,
                                 g_strcmp0(banner_style, "suspicious") == 0
                                     ? "nion-idn-banner-suspicious"
                                     : "nion-idn-banner-info");
    }
    gtk_widget_set_visible(app->idn_banner, banner != NULL);

    if (idn->risk != NION_IDN_SAFE) {
        gchar *tip = g_strdup_printf("%s\n\nResolves to: %s",
                                     idn->reason ? idn->reason : "",
                                     idn->ascii ? idn->ascii : "");
        gtk_widget_set_tooltip_text(app->address, tip);
        gtk_widget_add_css_class(app->address,
                                 idn->risk == NION_IDN_SUSPICIOUS
                                     ? "nion-idn-suspicious"
                                     : "nion-idn-notice");
        g_free(tip);
    }

    /* Measured, not assumed: the window test reads this line to know the notice
     * reached the address bar, since a CSS class is not visible from outside. */
    if (g_getenv("NION_TAB_DEBUG")) {
        /* banner= is what the visibility actually did, so a window test can read
         * the state instead of inspecting pixels of a label. */
        g_printerr("idn-notice host=%s kind=%d risk=%d ascii=%s banner=%s\n", host,
                   (gint)idn->kind, (gint)idn->risk,
                   idn->ascii ? idn->ascii : "",
                   banner ? banner : "(hidden)");
    }

    g_free(banner);
    nion_idn_verdict_free(idn);
    g_free(host);
}

/* v2.4.1: the address of the link the pointer is over. Called with the URI from
 * WebKit's hit test, or NULL to clear it when the pointer leaves a link, when
 * the tab changes or when a navigation starts. The text comes from
 * src/link-preview.c, where it can be tested without a display. */
void nion_update_link_preview(NionApp *app, const gchar *uri)
{
    if (!app || !app->link_preview)
        return;

    gchar *text = nion_link_preview_text(uri);
    gtk_label_set_text(GTK_LABEL(app->link_preview), text ? text : "");
    gtk_widget_set_visible(app->link_preview, text != NULL);

    /* Measured, not assumed: the window test reads this line to know the hover
     * reached the bottom line, since a hidden label is not observable from
     * outside the process. */
    if (g_getenv("NION_TAB_DEBUG"))
        g_printerr("link-preview visible=%s text=%s\n",
                   text ? "yes" : "no", text ? text : "(hidden)");

    g_free(text);
}

/* The notice has to follow the address as it is typed, not only when a page
 * finishes loading: the moment an imitation matters is the moment before the
 * user presses Enter, and on a failed or blocked load the page never arrives at
 * all. */
static void
on_address_changed_idn(GtkEditable *editable, gpointer user_data)
{
    (void)editable;
    nion_update_idn_notice(user_data);
}

void nion_update_controls(NionApp *app)
{
    if (!app->notebook)
        return;

    NionTab *tab = nion_current_tab(app);
    gboolean usable = tab != NULL && app->tor_ready;

    gtk_widget_set_sensitive(app->address, usable);
    gtk_widget_set_sensitive(app->reload_button, usable);
    gtk_widget_set_sensitive(app->back_button,
        usable && nion_tab_can_go_back(tab));
    gtk_widget_set_sensitive(app->forward_button,
        usable && webkit_web_view_can_go_forward(tab->web_view));

    if (tab) {
        if (tab->display_uri_override) {
            nion_set_address_text(app, tab->display_uri_override);
        } else {
            const gchar *uri = webkit_web_view_get_uri(tab->web_view);
            if (uri && !tab->home_page && !g_str_equal(uri, "about:blank"))
                nion_set_address_text(app, uri);
            else if (tab->home_page || !uri || g_str_equal(uri, "about:blank"))
                nion_set_address_text(app, "");
        }
    }

    nion_update_window_title(app, tab);
    nion_update_progress(app, tab);
    nion_update_onion_button(app);
    nion_update_site_info_button(app);
    if (app->site_info_window && gtk_widget_get_visible(app->site_info_window))
        nion_update_site_info(app);
    nion_update_bookmark_button(app);
    nion_update_idn_notice(app);
    /* A tab created while Tor is still bootstrapping must get its waiting
     * spinner now, not when the next log line arrives: a fresh tab may be the
     * only thing on screen. */
    nion_tabs_update_tor_waiting(app);
}

/* Resolve the .onion twin to offer for the current tab: prefer a freshly
 * advertised Onion-Location (tab->onion_location); otherwise fall back to the
 * remembered preferred onion for this clearnet site (v2.1 #5) so repeat
 * visits can offer the jump directly even when the page stops advertising. */
static gchar *nion_current_onion_for_tab(NionTab *tab)
{
    if (!tab || !tab->app || !tab->web_view)
        return NULL;
    if (tab->onion_location && *tab->onion_location)
        return g_strdup(tab->onion_location);

    const gchar *uri = webkit_web_view_get_uri(tab->web_view);
    if (!nion_uri_is_https_clearnet(uri))
        return NULL;
    gchar *site_key = nion_site_key_for_uri(uri);
    if (!site_key)
        return NULL;
    gchar *remembered = nion_preferred_onion_for_site_key(tab->app, site_key);
    g_free(site_key);
    return remembered;
}

/* The onion mark is drawn instead of shipped as a file. An asset would need a
 * meson install rule plus an icon-theme lookup that has to survive the AppImage
 * mount, and a path that resolves by luck is worse than a few lines of cairo.
 *
 * Shape: a solid bulb with a pointed top. The first attempt used concentric
 * arcs to suggest onion layers, which is closer to the Tor mark, but it was
 * rendered at 14 px and magnified to check: three 1 px arcs with 1.5 px gaps
 * antialias into one muddy band and the gaps turn it into something closer to
 * a bucket. A single inner arc was tried next and landed as a smudge along the
 * bottom edge. A plain silhouette is the only thing that stays crisp at this
 * size, so that is what ships. The label next to it carries the word, which is
 * what actually makes the badge readable. */
static void draw_onion_mark(GtkDrawingArea *area, cairo_t *cr, int width, int height,
                            gpointer user_data)
{
    (void)area;
    (void)user_data;

    const double w = (double)width;
    const double h = (double)height;
    const double base = MIN(w, h);
    const double cx = w / 2.0;
    const double cy = h * 0.60;
    const double rx = base * 0.34;
    const double ry = base * 0.31;
    const double tip = base * 0.20;

    cairo_set_source_rgba(cr, 0.54, 0.36, 0.71, 1.0);
    cairo_move_to(cr, cx, cy - ry - tip);
    cairo_curve_to(cr, cx + rx * 0.92, cy - ry * 0.75,
                   cx + rx * 1.00, cy + ry * 0.90,
                   cx, cy + ry);
    cairo_curve_to(cr, cx - rx * 1.00, cy + ry * 0.90,
                   cx - rx * 0.92, cy - ry * 0.75,
                   cx, cy - ry - tip);
    cairo_close_path(cr);
    cairo_fill(cr);
}

void nion_update_onion_button(NionApp *app)
{
    if (!app || !app->onion_button)
        return;

    NionTab *tab = nion_current_tab(app);
    gchar *onion = nion_current_onion_for_tab(tab);
    gboolean visible = onion && *onion;
    gboolean remembered = visible && tab &&
        !(tab->onion_location && *tab->onion_location);
    gtk_widget_set_visible(app->onion_button, visible);
    gtk_widget_set_sensitive(app->onion_button, visible && app->tor_ready);
    if (remembered) {
        gchar *tip = g_strdup_printf("Open the .onion version of this site (remembered): %s", onion);
        gtk_widget_set_tooltip_text(app->onion_button, tip);
        g_free(tip);
    } else {
        gtk_widget_set_tooltip_text(app->onion_button,
            visible ? onion : "No Onion-Location advertised by this page");
    }
    g_free(onion);
}

static void on_onion_button_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (!tab || !app->tor_ready)
        return;

    gchar *onion = nion_current_onion_for_tab(tab);
    if (onion && *onion)
        nion_new_tab(app, onion, TRUE);
    g_free(onion);
}

void nion_close_http_warning(NionTab *tab)
{
    if (!tab || !tab->http_warning_window)
        return;

    GtkWidget *window = tab->http_warning_window;
    tab->http_warning_window = NULL;
    gtk_window_destroy(GTK_WINDOW(window));
}

static void nion_cancel_http_warning_decision(NionTab *tab)
{
    if (!tab || !tab->http_warning_decision)
        return;

    webkit_policy_decision_ignore(tab->http_warning_decision);
    g_clear_object(&tab->http_warning_decision);
}

static void on_http_warning_cancel(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionTab *tab = user_data;
    if (!tab)
        return;

    nion_cancel_http_warning_decision(tab);
    g_clear_pointer(&tab->http_warning_uri, g_free);
    nion_close_http_warning(tab);
    if (tab->app && tab->app->tor_ready)
        nion_set_status(tab->app, "● TOR CONNECTED — HTTP navigation cancelled");
}

static void on_http_warning_continue(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionTab *tab = user_data;
    if (!tab || !tab->http_warning_uri)
        return;

    /* HTTPS-only can be turned on while the warning is open. Continue must
     * not reopen the plain HTTP address in that case. */
    if (tab->app && nion_https_only_blocks_http(tab->app->https_only, tab->http_warning_uri)) {
        nion_cancel_http_warning_decision(tab);
        gchar *uri = g_strdup(tab->http_warning_uri);
        g_clear_pointer(&tab->http_warning_uri, g_free);
        nion_close_http_warning(tab);
        tab->load_failed = TRUE;
        nion_show_error_page(tab,
                             "HTTPS required",
                             "Plain HTTP was refused",
                             "HTTPS-only is on. NiOn did not open this clearnet address over plain HTTP. .onion addresses stay on HTTP.",
                             uri,
                             TRUE);
        g_free(uri);
        if (tab->app->tor_ready)
            nion_set_status(tab->app, "● TOR CONNECTED — HTTPS REQUIRED");
        return;
    }

    gchar *origin = nion_http_origin_key(tab->http_warning_uri);
    g_free(tab->http_allowed_origin);
    tab->http_allowed_origin = origin;

    if (tab->http_warning_decision) {
        /* Classic path: the plain-HTTP navigation is still pending; resume it. */
        nion_policy_decision_use_for_uri(tab, tab->http_warning_decision, tab->http_warning_uri);
        g_clear_object(&tab->http_warning_decision);
    } else {
        /* Strict HTTPS refusal path: the auto-upgraded https:// attempt failed
         * (site has no HTTPS). No navigation is pending, so reload the
         * original clearnet URI now that the origin is explicitly allowed. */
        gchar *uri = g_strdup(tab->http_warning_uri);
        g_clear_pointer(&tab->http_warning_uri, g_free);
        nion_close_http_warning(tab);
        nion_load_uri(tab, uri);
        g_free(uri);
        if (tab->app && tab->app->tor_ready)
            nion_set_status(tab->app, "● TOR CONNECTED — plain HTTP allowed for this site (no HTTPS available)");
        return;
    }
    g_clear_pointer(&tab->http_warning_uri, g_free);
    nion_close_http_warning(tab);

    if (tab->app && tab->app->tor_ready)
        nion_set_status(tab->app, "● TOR CONNECTED — plain HTTP allowed for this tab");
}

static gboolean on_http_warning_close_request(GtkWindow *window, gpointer user_data)
{
    (void)window;
    NionTab *tab = user_data;
    if (tab) {
        tab->http_warning_window = NULL;
        nion_cancel_http_warning_decision(tab);
        g_clear_pointer(&tab->http_warning_uri, g_free);
        if (tab->app && tab->app->tor_ready)
            nion_set_status(tab->app, "● TOR CONNECTED — HTTP navigation cancelled");
    }
    return FALSE;
}

void nion_show_http_warning(NionTab *tab, const gchar *uri)
{
    if (!tab || !tab->app || !uri || !*uri)
        return;

    if (tab->http_warning_window) {
        gtk_window_present(GTK_WINDOW(tab->http_warning_window));
        return;
    }

    g_free(tab->http_warning_uri);
    tab->http_warning_uri = g_strdup(uri);

    GError *parse_error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &parse_error);
    const gchar *host = parsed ? g_uri_get_host(parsed) : NULL;

    GtkWidget *window = gtk_window_new();
    tab->http_warning_window = window;
    gtk_window_set_title(GTK_WINDOW(window), "Unencrypted clearnet connection");
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(tab->app->window));
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window), 500, -1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_margin_top(box, 20);
    gtk_widget_set_margin_bottom(box, 20);
    gtk_widget_set_margin_start(box, 20);
    gtk_widget_set_margin_end(box, 20);
    gtk_window_set_child(GTK_WINDOW(window), box);

    GtkWidget *heading = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(heading), "<b>Unencrypted clearnet connection</b>");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_box_append(GTK_BOX(box), heading);

    gchar *message_text = g_strdup_printf(
        "NiOn is about to open %s over plain HTTP. Tor still carries the request to an exit relay, "
        "but the connection between the exit relay and this clearnet website is not protected by HTTPS.",
        (host && *host) ? host : "this clearnet website");
    GtkWidget *message = gtk_label_new(message_text);
    g_free(message_text);
    gtk_label_set_wrap(GTK_LABEL(message), TRUE);
    gtk_label_set_xalign(GTK_LABEL(message), 0.0f);
    gtk_box_append(GTK_BOX(box), message);

    GtkWidget *url_label = gtk_label_new(uri);
    gtk_label_set_wrap(GTK_LABEL(url_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(url_label), PANGO_WRAP_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(url_label), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(url_label), 60);
    gtk_label_set_selectable(GTK_LABEL(url_label), TRUE);
    gtk_label_set_xalign(GTK_LABEL(url_label), 0.0f);
    gtk_widget_add_css_class(url_label, "nion-muted");
    gtk_box_append(GTK_BOX(box), url_label);

    GtkWidget *note = gtk_label_new(
        "Continue allows plain HTTP for this clearnet site in the current tab until you leave it. "
        "HTTP remains allowed for .onion services without this warning.");
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0.0f);
    gtk_widget_add_css_class(note, "nion-muted");
    gtk_box_append(GTK_BOX(box), note);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *continue_button = gtk_button_new_with_label("Continue");
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), continue_button);
    gtk_box_append(GTK_BOX(box), buttons);

    g_signal_connect(cancel, "clicked", G_CALLBACK(on_http_warning_cancel), tab);
    g_signal_connect(continue_button, "clicked", G_CALLBACK(on_http_warning_continue), tab);
    g_signal_connect(window, "close-request", G_CALLBACK(on_http_warning_close_request), tab);

    if (parsed)
        g_uri_unref(parsed);
    g_clear_error(&parse_error);

    nion_set_status(tab->app, "● TOR CONNECTED — HTTP WARNING");
    gtk_window_present(GTK_WINDOW(window));
}

static void nion_print_tab(NionTab *tab)
{
    if (!tab || !tab->app || !tab->web_view)
        return;

    NionApp *app = tab->app;
    if (tab->home_page) {
        nion_set_status(app, app->tor_ready
            ? "● TOR CONNECTED — NEW TAB HAS NOTHING TO PRINT"
            : "○ TOR NOT READY — NEW TAB HAS NOTHING TO PRINT");
        return;
    }

    WebKitPrintOperation *operation = webkit_print_operation_new(tab->web_view);
    WebKitPrintOperationResponse response = webkit_print_operation_run_dialog(
        operation, GTK_WINDOW(app->window));

    if (response == WEBKIT_PRINT_OPERATION_RESPONSE_PRINT)
        nion_set_status(app, app->tor_ready
            ? "● TOR CONNECTED — PRINT / PDF JOB STARTED"
            : "○ TOR NOT READY — PRINT / PDF JOB STARTED");
    else if (app->tor_ready)
        nion_set_status(app, "● TOR CONNECTED — PRINT CANCELLED");

    g_object_unref(operation);
}

/* WebKitGTK 6 / GTK4 removed the GdkEvent parameter from
 * WebKitWebView::context-menu. Keep this callback signature exact: an
 * extra legacy argument shifts hit_test_result/user_data and can turn
 * user_data into an invalid pointer as soon as the menu is opened. */

static void nion_permission_prompt_free(NionPermissionPrompt *prompt)
{
    if (!prompt)
        return;
    g_clear_object(&prompt->request);
    g_clear_object(&prompt->page);
    g_clear_pointer(&prompt->origin, g_free);
    g_free(prompt);
}

static gchar *nion_permission_prompt_label(guint mask)
{
    if ((mask & NION_PERMISSION_CAMERA) && (mask & NION_PERMISSION_MICROPHONE))
        return g_strdup("camera and microphone");
    if (mask & NION_PERMISSION_CAMERA)
        return g_strdup("camera");
    if (mask & NION_PERMISSION_MICROPHONE)
        return g_strdup("microphone");
    if (mask & NION_PERMISSION_GEOLOCATION)
        return g_strdup("location");
    if (mask & NION_PERMISSION_NOTIFICATIONS)
        return g_strdup("notifications");
    return g_strdup("this permission");
}

static void on_permission_prompt_chosen(GObject *source,
                                        GAsyncResult *result,
                                        gpointer user_data)
{
    NionPermissionPrompt *prompt = user_data;
    GError *error = NULL;
    gint choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(source), result, &error);

    NionTab *tab = prompt && prompt->page
        ? g_object_get_data(G_OBJECT(prompt->page), "nion-tab") : NULL;
    gboolean same_origin = FALSE;
    if (tab && tab->web_view) {
        gchar *current_origin = nion_web_origin_key_for_uri(
            webkit_web_view_get_uri(tab->web_view));
        same_origin = current_origin &&
            g_strcmp0(current_origin, prompt->origin) == 0;
        g_free(current_origin);
    }

    if (!error && choice == 1 && same_origin && tab && tab->app && tab->app->tor_ready) {
        nion_allow_permission_mask_temporarily(tab->app, prompt->origin,
                                               prompt->permission_mask);
        webkit_permission_request_allow(prompt->request);
        if (nion_current_tab(tab->app) == tab) {
            nion_set_status(tab->app,
                tab->app->is_private
                    ? "● TOR CONNECTED — PRIVATE PERMISSION ALLOWED TEMPORARILY"
                    : "● TOR CONNECTED — SITE PERMISSION ALLOWED TEMPORARILY");
            nion_update_site_info(tab->app);
        }
    } else {
        webkit_permission_request_deny(prompt->request);
        if (tab && tab->app && nion_current_tab(tab->app) == tab) {
            nion_set_status(tab->app, tab->app->tor_ready
                ? "● TOR CONNECTED — SITE PERMISSION BLOCKED"
                : "○ TOR NOT READY — SITE PERMISSION BLOCKED");
            nion_update_site_info(tab->app);
        }
    }

    g_clear_error(&error);
    nion_permission_prompt_free(prompt);
}

static void nion_show_permission_prompt(NionTab *tab,
                                        WebKitPermissionRequest *request,
                                        const gchar *origin,
                                        guint permission_mask)
{
    if (!tab || !tab->app || !request || !origin || permission_mask == 0) {
        if (request)
            webkit_permission_request_deny(request);
        return;
    }

    gchar *permission = nion_permission_prompt_label(permission_mask);
    gchar *message = g_strdup_printf("Allow %s to access your %s?", origin, permission);
    gchar *detail = NULL;
    if (permission_mask & NION_PERMISSION_GEOLOCATION) {
        detail = g_strdup(
            "Location access can reveal your real physical location to the site. "
            "Allow temporarily lasts only until this NiOn window closes.");
    } else if (permission_mask & (NION_PERMISSION_CAMERA | NION_PERMISSION_MICROPHONE)) {
        detail = g_strdup(
            "Device capture can expose sensitive audio/video to the site. "
            "WebRTC peer connections remain disabled. Allow temporarily lasts only until this NiOn window closes.");
    } else {
        detail = g_strdup(
            "Notifications can expose site activity through your desktop notification system. "
            "Allow temporarily lasts only until this NiOn window closes.");
    }

    GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", message);
    gtk_alert_dialog_set_detail(dialog, detail);
    const char *buttons[] = { "Block", "Allow temporarily", NULL };
    gtk_alert_dialog_set_buttons(dialog, buttons);
    gtk_alert_dialog_set_cancel_button(dialog, 0);
    gtk_alert_dialog_set_default_button(dialog, 0);
    gtk_alert_dialog_set_modal(dialog, TRUE);

    NionPermissionPrompt *prompt = g_new0(NionPermissionPrompt, 1);
    prompt->request = g_object_ref(request);
    prompt->page = g_object_ref(tab->page);
    prompt->origin = g_strdup(origin);
    prompt->permission_mask = permission_mask;

    gtk_alert_dialog_choose(dialog, GTK_WINDOW(tab->app->window), NULL,
                            on_permission_prompt_chosen, prompt);
    g_object_unref(dialog);
    g_free(detail);
    g_free(message);
    g_free(permission);
}

gboolean on_permission_request(WebKitWebView *web_view,
                                      WebKitPermissionRequest *request,
                                      gpointer user_data)
{
    NionTab *tab = user_data;
    if (!tab || !tab->app || !request) {
        if (request)
            webkit_permission_request_deny(request);
        return TRUE;
    }

    NionApp *app = tab->app;
    const gchar *uri = webkit_web_view_get_uri(web_view);
    gchar *origin = nion_web_origin_key_for_uri(uri);
    if (!origin) {
        webkit_permission_request_deny(request);
        return TRUE;
    }

    guint permission_mask = 0;
    if (WEBKIT_IS_GEOLOCATION_PERMISSION_REQUEST(request)) {
        permission_mask = NION_PERMISSION_GEOLOCATION;
    } else if (WEBKIT_IS_NOTIFICATION_PERMISSION_REQUEST(request)) {
        permission_mask = NION_PERMISSION_NOTIFICATIONS;
    } else if (WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request)) {
        WebKitUserMediaPermissionRequest *media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
        if (webkit_user_media_permission_is_for_display_device(media)) {
            /* Screen/display capture is outside the Stage-1 permission scope
             * and stays hard-blocked. */
            webkit_permission_request_deny(request);
            g_free(origin);
            return TRUE;
        }
        if (webkit_user_media_permission_is_for_video_device(media))
            permission_mask |= NION_PERMISSION_CAMERA;
        if (webkit_user_media_permission_is_for_audio_device(media))
            permission_mask |= NION_PERMISSION_MICROPHONE;
    } else if (WEBKIT_IS_DEVICE_INFO_PERMISSION_REQUEST(request)) {
        /* WebKit may request device-info access after camera/microphone access.
         * Allow it only if this origin already has a temporary media grant. */
        if (nion_permission_is_temporarily_allowed(app, origin, NION_PERMISSION_CAMERA) ||
            nion_permission_is_temporarily_allowed(app, origin, NION_PERMISSION_MICROPHONE))
            webkit_permission_request_allow(request);
        else
            webkit_permission_request_deny(request);
        g_free(origin);
        return TRUE;
    } else {
        /* Clipboard read, pointer lock, DRM, storage-access, XR and future
         * permission classes remain deny-by-default until explicitly scoped. */
        webkit_permission_request_deny(request);
        g_free(origin);
        return TRUE;
    }

    if (permission_mask == 0) {
        webkit_permission_request_deny(request);
        g_free(origin);
        return TRUE;
    }

    if (nion_permission_mask_is_temporarily_allowed(app, origin, permission_mask)) {
        webkit_permission_request_allow(request);
        g_free(origin);
        return TRUE;
    }

    nion_show_permission_prompt(tab, request, origin, permission_mask);
    g_free(origin);
    return TRUE;
}

static void on_notebook_switch_page(GtkNotebook *notebook,
                                    GtkWidget *page,
                                    guint page_num,
                                    gpointer user_data)
{
    (void)notebook;
    (void)page;
    (void)page_num;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);

    /* v2.4.1: a hover hint describes the tab that was on screen; switching away
     * must not leave that address describing a different page. */
    nion_update_link_preview(app, NULL);

    /* v2.1 tab discard: switching to a suspended tab revives it through the
     * normal Tor-gated load path, and the freshly active tab is marked
     * recently-used so the background sweep leaves it alone. */
    if (tab) {
        if (tab->discarded)
            nion_resume_discarded_tab(tab);
        nion_tab_touch(tab);
    }

    if (tab && app->tor_ready && webkit_web_view_is_loading(tab->web_view) &&
        !tab->home_page && !tab->error_page) {
        gint percent = (gint)(webkit_web_view_get_estimated_load_progress(tab->web_view) * 100.0 + 0.5);
        gchar *status = g_strdup_printf("● TOR CONNECTED — loading %d%%", percent);
        nion_set_status(app, status);
        g_free(status);
    } else if (tab && tab->error_page) {
        /* Keep the error category already shown in the page/status when possible. */
    } else if (app->tor_ready) {
        nion_set_status(app, nion_tab_has_mixed_content(tab)
            ? "● TOR CONNECTED — MIXED CONTENT DETECTED"
            : "● TOR CONNECTED");
    }

    nion_update_controls(app);
    if (app->find_bar && gtk_widget_get_visible(app->find_bar))
        nion_find_run(app);
    nion_schedule_session_save(app);
}

static gboolean on_discard_sweep_tick(gpointer user_data)
{
    NionApp *app = user_data;
    if (!app || app->shutting_down)
        return G_SOURCE_REMOVE;
    gint before = nion_count_discarded_tabs(app);
    nion_discard_idle_tabs(app);
    if (nion_count_discarded_tabs(app) != before)
        nion_refresh_home_pages(app);
    return G_SOURCE_CONTINUE;
}

static void on_notebook_page_reordered(GtkNotebook *notebook,
                                       GtkWidget *child,
                                       guint page_num,
                                       gpointer user_data)
{
    NionApp *app = user_data;
    if (!app || app->normalizing_tab_order)
        return;

    NionTab *tab = child ? g_object_get_data(G_OBJECT(child), "nion-tab") : NULL;
    if (tab) {
        gint pinned_count = nion_count_pinned_tabs(app);
        gint target = -1;
        if (tab->pinned && (gint)page_num >= pinned_count)
            target = MAX(pinned_count - 1, 0);
        else if (!tab->pinned && (gint)page_num < pinned_count)
            target = pinned_count;

        if (target >= 0 && target != (gint)page_num) {
            app->normalizing_tab_order = TRUE;
            gtk_notebook_reorder_child(notebook, child, target);
            app->normalizing_tab_order = FALSE;
        }
    }

    nion_schedule_session_save(app);
}

static void on_new_tab_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    nion_new_tab(user_data, NULL, TRUE);
}

void action_new_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_new_tab(user_data, NULL, TRUE);
}

void action_close_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionTab *tab = nion_current_tab(user_data);
    if (tab)
        nion_close_tab(tab);
}

void action_reopen_closed_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_reopen_closed_tab(user_data);
}

void action_focus_location(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;
    if (app->tor_ready) {
        gtk_widget_grab_focus(app->address);
        gtk_editable_select_region(GTK_EDITABLE(app->address), 0, -1);
    }
}

void action_reload(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab && app->tor_ready) {
        if (tab->web_process_terminated) {
            nion_reload_crashed_tab(tab);
            return;
        }
        nion_clear_retry(tab);
        tab->load_failed = FALSE;
        tab->error_page = FALSE;
        g_clear_pointer(&tab->display_uri_override, g_free);
        webkit_web_view_reload(tab->web_view);
    }
}

void action_hard_reload(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab && app->tor_ready) {
        if (tab->web_process_terminated) {
            nion_reload_crashed_tab(tab);
            return;
        }
        nion_clear_retry(tab);
        tab->load_failed = FALSE;
        tab->error_page = FALSE;
        g_clear_pointer(&tab->display_uri_override, g_free);
        webkit_web_view_reload_bypass_cache(tab->web_view);
        nion_set_status(app, "● TOR CONNECTED — HARD RELOAD");
    }
}

static void nion_set_zoom(NionApp *app, gdouble zoom)
{
    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;

    gint percent = nion_zoom_percent(zoom);
    zoom = (gdouble)percent / 100.0;
    webkit_web_view_set_zoom_level(tab->web_view, zoom);

    if (!tab->home_page && !tab->error_page) {
        const gchar *uri = webkit_web_view_get_uri(tab->web_view);
        gchar *key = nion_site_zoom_key_for_uri(uri);
        if (key) {
            if (nion_remember_site_zoom(app, key, percent))
                nion_save_site_zoom(app);
            g_free(key);
        }
    }

    gchar *status = g_strdup_printf(app->tor_ready
        ? "● TOR CONNECTED — ZOOM %d%%"
        : "○ TOR NOT READY — ZOOM %d%%",
        percent);
    nion_set_status(app, status);
    g_free(status);
}

void action_zoom_in(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab)
        nion_set_zoom(app, webkit_web_view_get_zoom_level(tab->web_view) + 0.1);
}

void action_zoom_out(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab)
        nion_set_zoom(app, webkit_web_view_get_zoom_level(tab->web_view) - 0.1);
}

void action_zoom_reset(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    nion_set_zoom(user_data, 1.0);
}

/* Reader mode (2.2.4). Toggles a user style sheet on the current tab; the sheet
 * persists across navigation until it is switched off again. */
void action_reader_mode(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;

    /* No generic status line exists (status_label tracks Tor), so the only
     * feedback is that the page restyles itself immediately. */
    nion_reader_toggle(tab);
}

/* ---- v2.4.0 #4: Reader typography ----
 *
 * The menu is the whole UI: one action per direction, no new dialog. Each action
 * moves one value inside the bound declared in src/reader.h, writes the
 * preferences, and re-renders the sheet only when Reader is already on —
 * changing text size must not switch Reader on by itself.
 */
static void nion_reader_commit(NionApp *app)
{
    NionReaderPrefs prefs = nion_reader_prefs_from_app(app);
    app->reader_font_px = prefs.font_px;
    app->reader_measure_em = prefs.measure_em;
    app->reader_theme = prefs.theme;

    /* No-op in a Private Window: its preferences stay in memory. */
    nion_save_preferences(app);

    /* Reader feedback must not hide a Tor error or a bootstrap in progress. */
    if (app->tor_ready && !app->tor_failed) {
        gchar *text = g_strdup_printf("● READER — %dpx text, %dem column, %s theme",
                                      prefs.font_px, prefs.measure_em,
                                      nion_reader_theme_id(prefs.theme));
        nion_set_status(app, text);
        g_free(text);
    }

    NionTab *tab = nion_current_tab(app);
    if (tab)
        nion_reader_refresh(tab);
}

void action_reader_font_larger(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app)
        return;
    NionReaderPrefs prefs = nion_reader_prefs_from_app(app);
    app->reader_font_px = MIN(prefs.font_px + NION_READER_FONT_STEP_PX,
                             NION_READER_FONT_MAX_PX);
    nion_reader_commit(app);
}

void action_reader_font_smaller(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app)
        return;
    NionReaderPrefs prefs = nion_reader_prefs_from_app(app);
    app->reader_font_px = MAX(prefs.font_px - NION_READER_FONT_STEP_PX,
                             NION_READER_FONT_MIN_PX);
    nion_reader_commit(app);
}

void action_reader_measure_wider(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app)
        return;
    NionReaderPrefs prefs = nion_reader_prefs_from_app(app);
    app->reader_measure_em = MIN(prefs.measure_em + NION_READER_MEASURE_STEP_EM,
                                NION_READER_MEASURE_MAX_EM);
    nion_reader_commit(app);
}

void action_reader_measure_narrower(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app)
        return;
    NionReaderPrefs prefs = nion_reader_prefs_from_app(app);
    app->reader_measure_em = MAX(prefs.measure_em - NION_READER_MEASURE_STEP_EM,
                                NION_READER_MEASURE_MIN_EM);
    nion_reader_commit(app);
}

static void nion_reader_set_theme(NionApp *app, NionReaderTheme theme)
{
    if (!app)
        return;
    app->reader_theme = theme;
    nion_reader_commit(app);
}

void action_reader_theme_light(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    nion_reader_set_theme(user_data, NION_READER_THEME_LIGHT);
}

void action_reader_theme_dark(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    nion_reader_set_theme(user_data, NION_READER_THEME_DARK);
}

void action_reader_theme_sepia(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    nion_reader_set_theme(user_data, NION_READER_THEME_SEPIA);
}

/* ---- v2.4.0 #8: onion client authorization ----
 *
 * One file, one key. Tor reads the directory at start-up only, so the status line
 * says what actually happens: the key takes effect after NiOn restarts. Saying
 * "key added" and letting the user retry the onion in the same session would be a
 * lie the interface tells about itself.
 */
static void nion_onion_auth_report(NionApp *app, const gchar *text)
{
    nion_set_status(app, text);
}

static void on_onion_key_file_chosen(GObject *source, GAsyncResult *result, gpointer user_data)
{
    NionApp *app = user_data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (!file) {
        /* Cancelling is not a failure. */
        g_clear_error(&error);
        return;
    }

    /* A Private Window may use existing keys but must not write a new one: a
     * credential produced in an ephemeral session would outlive the window. */
    if (app->is_private || !app->onion_auth_dir) {
        nion_onion_auth_report(app, "● ONION KEYS CANNOT BE IMPORTED IN A PRIVATE WINDOW");
        g_object_unref(file);
        g_clear_error(&error);
        return;
    }

    gchar *path = g_file_get_path(file);
    g_object_unref(file);
    if (!path) {
        nion_onion_auth_report(app, "● THAT FILE HAS NO PATH NION CAN READ");
        return;
    }

    gchar *content = NULL;
    if (!g_file_get_contents(path, &content, NULL, &error)) {
        gchar *text = g_strdup_printf("● KEY NOT IMPORTED — %s",
                                      error && error->message ? error->message : "unreadable file");
        nion_onion_auth_report(app, text);
        g_free(text);
        g_clear_error(&error);
        g_free(path);
        return;
    }
    g_free(path);

    gchar *written = nion_onion_auth_write(app->onion_auth_dir, content, &error);
    g_free(content);

    if (!written) {
        gchar *text = g_strdup_printf("● KEY NOT IMPORTED — %s",
                                      error && error->message ? error->message : "invalid key");
        nion_onion_auth_report(app, text);
        g_free(text);
        g_clear_error(&error);
        return;
    }
    g_free(written);

    guint count = nion_onion_auth_count(app->onion_auth_dir);
    gchar *text = g_strdup_printf("● ONION KEY STORED (%u key%s) — "
                                  "takes effect after NiOn restarts",
                                  count, count == 1 ? "" : "s");
    nion_onion_auth_report(app, text);
    g_free(text);
}

void action_import_onion_key(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app || !app->window)
        return;

    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog,
        "Import Onion Client Key — the *.auth_private file, one key per file");

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Onion client keys (*.auth_private)");
    gtk_file_filter_add_pattern(filter, "*" NION_ONION_AUTH_SUFFIX);
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));

    gtk_file_dialog_open(dialog, GTK_WINDOW(app->window), NULL,
                         on_onion_key_file_chosen, app);
    g_object_unref(filters);
    g_object_unref(dialog);
}

/* ---- v2.4.0 #6: named tab groups ----
 *
 * The cheap 80%: a name and a list of addresses. The name is display text only —
 * it is never a path and never a key in the file — and every address goes through
 * the same validator the address bar uses when the group is saved and again when
 * it is opened.
 */

static GPtrArray *nion_tab_groups_loaded(NionApp *app)
{
    GPtrArray *groups = g_ptr_array_new_with_free_func(
        (GDestroyNotify)nion_tab_group_free);
    if (!app || !app->tab_groups_file)
        return groups;

    NionTabGroupStats stats;
    GError *error = NULL;
    if (!nion_tab_groups_read(app->tab_groups_file, groups, &stats, &error)) {
        g_warning("tab groups: %s", error ? error->message : "unreadable file");
        g_clear_error(&error);
        g_ptr_array_set_size(groups, 0);
    }
    return groups;
}

/* The addresses a group should contain. Pinned tabs are skipped on purpose: they
 * belong to the session, not to a reading set. The internal home page and error
 * pages have no address to remember, so they are skipped too. */
static GPtrArray *nion_tab_group_collect(NionApp *app, guint *pinned_skipped)
{
    GPtrArray *uris = g_ptr_array_new_with_free_func(g_free);
    if (pinned_skipped)
        *pinned_skipped = 0;
    if (!app || !app->notebook)
        return uris;

    gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook));
    for (gint i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->notebook), i);
        NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;
        if (!tab || tab->home_page || tab->error_page)
            continue;
        if (tab->pinned) {
            if (pinned_skipped)
                (*pinned_skipped)++;
            continue;
        }
        const gchar *uri = nion_tab_recorded_uri(tab);
        if (!uri || !*uri)
            continue;
        gboolean duplicate = FALSE;
        for (guint u = 0; u < uris->len; u++) {
            if (g_strcmp0(g_ptr_array_index(uris, u), uri) == 0) {
                duplicate = TRUE;
                break;
            }
        }
        if (!duplicate)
            g_ptr_array_add(uris, g_strdup(uri));
    }
    return uris;
}

static void nion_tab_groups_save(NionApp *app, const gchar *raw_name, GtkWindow *dialog)
{
    gchar *name = nion_tab_group_clean_name(raw_name);
    if (!name) {
        nion_set_status(app, "● TAB GROUP NEEDS A NAME");
        return;
    }

    guint pinned = 0;
    GPtrArray *uris = nion_tab_group_collect(app, &pinned);
    if (uris->len == 0) {
        g_ptr_array_free(uris, TRUE);
        g_free(name);
        nion_set_status(app, "● NOTHING TO SAVE — NO ADDRESSED, UNPINNED TABS");
        return;
    }

    GPtrArray *groups = nion_tab_groups_loaded(app);

    /* Saving the same name twice replaces the earlier group: a group is a name for
     * a set, and two groups with one name would be indistinguishable in the list. */
    for (guint i = 0; i < groups->len; i++) {
        NionTabGroup *existing = g_ptr_array_index(groups, i);
        if (existing && g_strcmp0(existing->name, name) == 0) {
            g_ptr_array_remove_index(groups, i);
            break;
        }
    }

    if (groups->len >= NION_MAX_TAB_GROUPS) {
        g_ptr_array_free(uris, TRUE);
        g_ptr_array_free(groups, TRUE);
        g_free(name);
        nion_set_status(app, "● TAB GROUP LIMIT REACHED — DELETE ONE FIRST");
        return;
    }

    NionTabGroup *group = g_new0(NionTabGroup, 1);
    group->name = g_strdup(name);
    group->n_uris = uris->len;
    group->uris = (gchar **)g_ptr_array_free(uris, FALSE);
    g_ptr_array_add(groups, group);

    GError *error = NULL;
    guint stored = nion_tab_groups_write(app->tab_groups_file, groups, &error);
    if (error) {
        gchar *text = g_strdup_printf("● TAB GROUP NOT SAVED — %s",
                                      error->message ? error->message : "write failed");
        nion_set_status(app, text);
        g_free(text);
        g_clear_error(&error);
    } else {
        gchar *text = g_strdup_printf("● TAB GROUP SAVED — %s (%u tabs%s)",
                                      name, stored ? group->n_uris : 0,
                                      pinned ? ", pinned tabs left out" : "");
        nion_set_status(app, text);
        g_free(text);
    }

    g_ptr_array_free(groups, TRUE);
    g_free(name);
    if (dialog)
        gtk_window_destroy(dialog);
}

static void on_tab_group_save_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    GtkWindow *dialog = g_object_get_data(G_OBJECT(app->window), "nion-tab-group-dialog");
    GtkWidget *entry = g_object_get_data(G_OBJECT(app->window), "nion-tab-group-entry");
    if (!dialog || !entry)
        return;
    nion_tab_groups_save(app, gtk_editable_get_text(GTK_EDITABLE(entry)), dialog);
}

static void on_tab_group_cancel_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    GtkWindow *dialog = g_object_get_data(G_OBJECT(app->window), "nion-tab-group-dialog");
    if (dialog)
        gtk_window_destroy(dialog);
}

void action_save_tab_group(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app || !app->window)
        return;

    /* A Private Window has no tab_groups_file at all: saving there would put that
     * window's addresses on disk, which is the trail the window exists to avoid. */
    if (!app->tab_groups_file) {
        nion_set_status(app, "● TAB GROUPS ARE NOT SAVED FROM A PRIVATE WINDOW");
        return;
    }

    GtkWindow *existing = g_object_get_data(G_OBJECT(app->window), "nion-tab-group-dialog");
    if (existing) {
        gtk_window_present(existing);
        return;
    }

    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Save Tabs as Group");
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(app->window));
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
    gtk_window_set_default_size(GTK_WINDOW(window), 460, -1);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(GTK_WINDOW(window), box);

    GtkWidget *heading = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(heading), "<b>Name this set of tabs</b>");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_box_append(GTK_BOX(box), heading);

    GtkWidget *entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), "Reading");
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
    gtk_box_append(GTK_BOX(box), entry);

    GtkWidget *note = gtk_label_new("Pinned tabs are not included; they belong to the session.");
    gtk_label_set_xalign(GTK_LABEL(note), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_add_css_class(note, "nion-muted");
    gtk_box_append(GTK_BOX(box), note);

    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    GtkWidget *cancel = gtk_button_new_with_label("Cancel");
    GtkWidget *save = gtk_button_new_with_label("Save");
    gtk_widget_add_css_class(save, "suggested-action");
    gtk_box_append(GTK_BOX(buttons), cancel);
    gtk_box_append(GTK_BOX(buttons), save);
    gtk_box_append(GTK_BOX(box), buttons);

    g_object_set_data(G_OBJECT(app->window), "nion-tab-group-dialog", window);
    g_object_set_data(G_OBJECT(app->window), "nion-tab-group-entry", entry);
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_tab_group_cancel_clicked), app);
    g_signal_connect(save, "clicked", G_CALLBACK(on_tab_group_save_clicked), app);
    /* Not swapped: the handler reads the app from user_data. A swapped
     * connection passes the entry there, and Return then dereferences it as
     * an app. */
    g_signal_connect(entry, "activate",
                     G_CALLBACK(on_tab_group_save_clicked), app);

    gtk_window_present(GTK_WINDOW(window));
    gtk_widget_grab_focus(entry);
}

static void nion_tab_groups_render(NionApp *app, GtkWidget *list);
static void on_tab_group_open_all_clicked(GtkButton *button, gpointer user_data);

static void on_tab_group_delete_clicked(GtkButton *button, gpointer user_data)
{
    NionApp *app = user_data;
    GtkWidget *list = g_object_get_data(G_OBJECT(button), "nion-group-list");
    const gchar *name = g_object_get_data(G_OBJECT(button), "nion-group-name");
    GtkWindow *window = g_object_get_data(G_OBJECT(button), "nion-group-window");
    if (!app || !name)
        return;

    GPtrArray *groups = nion_tab_groups_loaded(app);
    for (guint i = 0; i < groups->len; i++) {
        NionTabGroup *group = g_ptr_array_index(groups, i);
        if (group && g_strcmp0(group->name, name) == 0) {
            g_ptr_array_remove_index(groups, i);
            break;
        }
    }
    GError *error = NULL;
    nion_tab_groups_write(app->tab_groups_file, groups, &error);
    g_clear_error(&error);
    g_ptr_array_free(groups, TRUE);

    nion_set_status(app, "● TAB GROUP DELETED");
    if (list)
        nion_tab_groups_render(app, list);
    (void)window;
}

static void nion_tab_groups_render(NionApp *app, GtkWidget *list)
{
    GtkWidget *child = gtk_widget_get_first_child(list);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(list), child);
        child = next;
    }

    GPtrArray *groups = nion_tab_groups_loaded(app);
    if (groups->len == 0) {
        GtkWidget *empty = gtk_label_new("No groups saved yet. Use ☰ → Save Tabs as Group…");
        gtk_label_set_xalign(GTK_LABEL(empty), 0.0f);
        gtk_widget_add_css_class(empty, "nion-muted");
        gtk_box_append(GTK_BOX(list), empty);
        g_ptr_array_free(groups, TRUE);
        return;
    }

    for (guint i = 0; i < groups->len; i++) {
        NionTabGroup *group = g_ptr_array_index(groups, i);
        if (!group)
            continue;

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        GtkWidget *label = gtk_label_new(NULL);
        gchar *markup = g_markup_printf_escaped("<b>%s</b> — %u tab%s",
                                               group->name, group->n_uris,
                                               group->n_uris == 1 ? "" : "s");
        gtk_label_set_markup(GTK_LABEL(label), markup);
        g_free(markup);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
        gtk_widget_set_hexpand(label, TRUE);
        gtk_box_append(GTK_BOX(row), label);

        /* One button that opens the whole group. Opening only the first address
         * would make the button mean something the feature does not. */
        GtkWidget *open = gtk_button_new_with_label("Open");
        gtk_widget_add_css_class(open, "suggested-action");
        g_object_set_data(G_OBJECT(open), "nion-group-name", group->name);
        g_signal_connect(open, "clicked", G_CALLBACK(on_tab_group_open_all_clicked), app);
        gtk_box_append(GTK_BOX(row), open);

        GtkWidget *del = gtk_button_new_with_label("Delete");
        gtk_widget_add_css_class(del, "destructive-action");
        g_object_set_data(G_OBJECT(del), "nion-group-name", group->name);
        g_object_set_data(G_OBJECT(del), "nion-group-list", list);
        g_signal_connect(del, "clicked", G_CALLBACK(on_tab_group_delete_clicked), app);
        gtk_box_append(GTK_BOX(row), del);

        gtk_box_append(GTK_BOX(list), row);
    }
    g_ptr_array_free(groups, TRUE);
}

/* Opens every address in one group. One window cannot keep the group alive after
 * the dialog closes, so the addresses are re-read and opened in order. */
static void on_tab_group_open_all_clicked(GtkButton *button, gpointer user_data)
{
    NionApp *app = user_data;
    const gchar *name = g_object_get_data(G_OBJECT(button), "nion-group-name");
    if (!app || !name)
        return;

    GPtrArray *groups = nion_tab_groups_loaded(app);
    guint opened = 0;
    for (guint i = 0; i < groups->len; i++) {
        NionTabGroup *group = g_ptr_array_index(groups, i);
        if (!group || g_strcmp0(group->name, name) != 0)
            continue;
        for (guint u = 0; u < group->n_uris; u++) {
            nion_new_tab(app, group->uris[u], FALSE);
            opened++;
        }
        break;
    }
    g_ptr_array_free(groups, TRUE);

    gchar *text = g_strdup_printf("● TAB GROUP OPENED — %u tab%s", opened,
                                  opened == 1 ? "" : "s");
    nion_set_status(app, text);
    g_free(text);
}

void action_open_tab_groups(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (!app || !app->window)
        return;

    GtkWindow *existing = g_object_get_data(G_OBJECT(app->window), "nion-tab-groups-window");
    if (existing) {
        gtk_window_present(existing);
        return;
    }

    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "Tab Groups");
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(app->window));
    gtk_window_set_default_size(GTK_WINDOW(window), 520, 360);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_window_set_child(GTK_WINDOW(window), box);

    GtkWidget *heading = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(heading), "<b>Saved tab groups</b>");
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_box_append(GTK_BOX(box), heading);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroller, TRUE);
    GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), list);
    gtk_box_append(GTK_BOX(box), scroller);

    nion_tab_groups_render(app, list);

    GtkWidget *close = gtk_button_new_with_label("Close");
    gtk_widget_set_halign(close, GTK_ALIGN_END);
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_window_destroy), window);
    gtk_box_append(GTK_BOX(box), close);

    g_object_set_data(G_OBJECT(app->window), "nion-tab-groups-window", window);
    gtk_window_present(GTK_WINDOW(window));
}

static void nion_find_set_result(NionApp *app, const gchar *text)
{
    if (app && app->find_match_label)
        gtk_label_set_text(GTK_LABEL(app->find_match_label), text ? text : "");
}

/* WebKit hands over a total and nothing else, so the label is assembled from
 * the total plus the position this file keeps. Two behaviours worth naming:
 *
 * - G_MAXUINT means WebKit stopped counting at its own ceiling. Reporting that
 *   as a plain number would be a lie, so the total prints as "1000+" and the
 *   position drops to a bare count, because "3 of 1000+" would imply the
 *   hundredth match is somewhere it is not.
 * - The index is clamped against the total on every render instead of only
 *   when it changes. A page that finishes loading mid-search shrinks the total
 *   under a stale index, and rendering 7 of 3 is worse than rendering 3 of 3. */
static void nion_find_render_label(NionApp *app)
{
    if (!app || !app->find_match_label)
        return;

    gchar *label = nion_find_format_label(app->find_index, app->find_total);
    nion_find_set_result(app, label);
    g_free(label);

    /* The formatting step clamps, so mirror the clamped value back. Otherwise
     * a stale index could survive a shrinking total and the next step would
     * start from a position the label never showed. */
    if (app->find_total > 0) {
        if (app->find_index < 1)
            app->find_index = 1;
        if (app->find_index > app->find_total)
            app->find_index = app->find_total;
    }
}

void on_find_found(WebKitFindController *controller, guint match_count, gpointer user_data)
{
    (void)controller;
    NionTab *tab = user_data;
    if (!tab || nion_current_tab(tab->app) != tab || !gtk_widget_get_visible(tab->app->find_bar))
        return;

    NionApp *app = tab->app;

    /* found-text fires for search_next and search_previous as well, and on
     * WebKitGTK 2.52.6 a step reports match_count as 1 regardless of how many
     * matches the document actually has. Measured directly: a fresh search for
     * "Tor" reported 5, then the first step reported 1. Trusting that number
     * made the counter read "1 of 1" the moment anyone pressed next, which is
     * exactly what this change is supposed to prevent.
     *
     * So the total is accepted only from a search that started fresh. A step
     * cannot change how many matches a document contains, and if the page does
     * change underneath an open bar, the reload path runs a fresh search and
     * corrects the total anyway. */
    if (app->find_new_search) {
        app->find_total = match_count;
        app->find_index = 1;
        app->find_new_search = FALSE;
    }
    nion_find_render_label(app);
}

void on_find_failed(WebKitFindController *controller, gpointer user_data)
{
    (void)controller;
    NionTab *tab = user_data;
    if (tab && nion_current_tab(tab->app) == tab && gtk_widget_get_visible(tab->app->find_bar)) {
        tab->app->find_total = 0;
        tab->app->find_index = 0;
        nion_find_set_result(tab->app, "No matches");
    }
}

static void nion_find_run(NionApp *app)
{
    NionTab *tab = nion_current_tab(app);
    if (!tab || !app->find_entry)
        return;
    const gchar *text = gtk_editable_get_text(GTK_EDITABLE(app->find_entry));
    WebKitFindController *controller = webkit_web_view_get_find_controller(tab->web_view);
    if (!text || !*text) {
        webkit_find_controller_search_finish(controller);
        app->find_total = 0;
        app->find_index = 0;
        app->find_new_search = FALSE;
        nion_find_set_result(app, "");
        return;
    }
    /* Any call here starts a new search: either the entry changed, the bar was
     * opened, or the page reloaded under an open bar. The position restarts at
     * the first match, and the flag lets on_find_found know this total belongs
     * to a fresh query rather than to a step. */
    app->find_new_search = TRUE;
    app->find_total = 0;
    app->find_index = 1;
    webkit_find_controller_search(controller, text,
        WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, 1000);
}

static void nion_find_open(NionApp *app)
{
    if (!app || !app->find_bar)
        return;
    gtk_widget_set_visible(app->find_bar, TRUE);
    gtk_widget_grab_focus(app->find_entry);
    gtk_editable_select_region(GTK_EDITABLE(app->find_entry), 0, -1);
    nion_find_run(app);
}

static void nion_find_close(NionApp *app)
{
    if (!app || !app->find_bar)
        return;
    NionTab *tab = nion_current_tab(app);
    if (tab)
        webkit_find_controller_search_finish(webkit_web_view_get_find_controller(tab->web_view));
    gtk_widget_set_visible(app->find_bar, FALSE);
    app->find_total = 0;
    app->find_index = 0;
    app->find_new_search = FALSE;
    nion_find_set_result(app, "");
    if (tab)
        gtk_widget_grab_focus(GTK_WIDGET(tab->web_view));
}

void action_find(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    nion_find_open(user_data);
}

static void on_find_entry_changed(GtkEditable *editable, gpointer user_data)
{
    (void)editable;
    nion_find_run(user_data);
}

/* The counter steps here rather than in on_find_found, because found-text
 * cannot tell a step from a fresh search. Wrapping is done by hand so the label
 * stays truthful: WebKit searches with WRAP_AROUND, so going past the last
 * match lands back on the first, and the counter has to follow that instead of
 * printing "18 of 17". The label is updated immediately, without waiting for
 * found-text, because that signal may not fire again when the search does not
 * actually move (a single match, for instance). */
static void on_find_prev_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;
    if (app->find_total > 0) {
        app->find_index = nion_find_step_position(app->find_index, app->find_total, -1);
        nion_find_render_label(app);
    }
    webkit_find_controller_search_previous(webkit_web_view_get_find_controller(tab->web_view));
}

static void on_find_next_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (!tab)
        return;
    if (app->find_total > 0) {
        app->find_index = nion_find_step_position(app->find_index, app->find_total, 1);
        nion_find_render_label(app);
    }
    webkit_find_controller_search_next(webkit_web_view_get_find_controller(tab->web_view));
}

static void on_find_close_clicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    nion_find_close(user_data);
}

static gboolean on_find_key_pressed(GtkEventControllerKey *controller,
                                    guint keyval, guint keycode,
                                    GdkModifierType state, gpointer user_data)
{
    (void)controller; (void)keycode;
    NionApp *app = user_data;
    if (keyval == GDK_KEY_Escape) {
        nion_find_close(app);
        return TRUE;
    }
    if (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
        NionTab *tab = nion_current_tab(app);
        if (!tab)
            return TRUE;
        WebKitFindController *find = webkit_web_view_get_find_controller(tab->web_view);
        if (state & GDK_SHIFT_MASK) {
            if (app->find_total > 0) {
                app->find_index = nion_find_step_position(app->find_index, app->find_total, -1);
                nion_find_render_label(app);
            }
            webkit_find_controller_search_previous(find);
        } else {
            if (app->find_total > 0) {
                app->find_index = nion_find_step_position(app->find_index, app->find_total, 1);
                nion_find_render_label(app);
            }
            webkit_find_controller_search_next(find);
        }
        return TRUE;
    }
    return FALSE;
}

static void nion_sync_fullscreen_chrome(NionApp *app)
{
    gboolean fullscreen = gtk_window_is_fullscreen(GTK_WINDOW(app->window));
    if (app->toolbar)
        gtk_widget_set_visible(app->toolbar, !fullscreen);
    if (app->status_label)
        gtk_widget_set_visible(app->status_label, !fullscreen);
    if (app->link_preview)
        gtk_widget_set_visible(app->link_preview, !fullscreen);
    if (app->notebook)
        gtk_notebook_set_show_tabs(GTK_NOTEBOOK(app->notebook), !fullscreen);
    if (fullscreen) {
        if (app->progress_bar)
            gtk_widget_set_visible(app->progress_bar, FALSE);
        nion_find_close(app);
    } else {
        nion_update_controls(app);
    }
}

static void on_window_fullscreen_notify(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)object; (void)pspec;
    nion_sync_fullscreen_chrome(user_data);
}

void action_print(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;
    nion_print_tab(nion_current_tab(app));
}

void action_fullscreen(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action; (void)parameter;
    NionApp *app = user_data;
    if (gtk_window_is_fullscreen(GTK_WINDOW(app->window)))
        gtk_window_unfullscreen(GTK_WINDOW(app->window));
    else
        gtk_window_fullscreen(GTK_WINDOW(app->window));
}

void action_back(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_go_back(user_data);
}

void action_forward(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;
    NionTab *tab = nion_current_tab(app);
    if (tab && app->tor_ready && webkit_web_view_can_go_forward(tab->web_view)) {
        nion_prepare_normal_navigation(tab);
        webkit_web_view_go_forward(tab->web_view);
    }
}

static void nion_cycle_tab(NionApp *app, gint direction)
{
    gint pages = gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook));
    if (pages <= 1)
        return;

    gint current = gtk_notebook_get_current_page(GTK_NOTEBOOK(app->notebook));
    gint next = (current + direction + pages) % pages;
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->notebook), next);
}

void action_next_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_cycle_tab(user_data, 1);
}

void action_show_all_tabs(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_show_tab_overflow((NionApp *)user_data);
}

void action_previous_tab(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    nion_cycle_tab(user_data, -1);
}

static gboolean on_about_activate_link(GtkAboutDialog *dialog,
                                              const gchar *uri,
                                              gpointer user_data)
{
    NionApp *app = user_data;
    if (!app || !uri || !*uri)
        return TRUE;

    /* Never hand About links to the desktop's default browser. Repository and
     * future HTTP(S) links stay inside NiOn and therefore keep NiOn's Tor-only
     * network policy. */
    gchar *validation = NULL;
    if (nion_validate_uri(uri, &validation)) {
        nion_new_tab(app, uri, TRUE);
        gtk_window_destroy(GTK_WINDOW(dialog));
    } else if (app->tor_ready) {
        gchar *status = g_strdup_printf("● TOR CONNECTED — ABOUT LINK BLOCKED: %s",
                                        validation ? validation : "unsupported address");
        nion_set_status(app, status);
        g_free(status);
    }
    g_free(validation);
    return TRUE;
}

void action_about(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;

    GtkWidget *dialog = gtk_about_dialog_new();
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(app->window));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_icon_name(GTK_WINDOW(dialog), NION_APP_ID);

    gtk_about_dialog_set_program_name(GTK_ABOUT_DIALOG(dialog), "NiOn");
    gtk_about_dialog_set_version(GTK_ABOUT_DIALOG(dialog), NION_VERSION);
    gtk_about_dialog_set_logo_icon_name(GTK_ABOUT_DIALOG(dialog), NION_APP_ID);
    gtk_about_dialog_set_comments(GTK_ABOUT_DIALOG(dialog),
        "NiOn (Minimal Onion) is a minimal Linux browser for clearnet and .onion sites, with all browsing routed through its bundled Tor runtime.");

    const gchar *authors[] = { "Jeannes Bryan", NULL };
    gtk_about_dialog_set_authors(GTK_ABOUT_DIALOG(dialog), authors);
    gtk_about_dialog_set_website(GTK_ABOUT_DIALOG(dialog), NION_REPOSITORY_URL);
    gtk_about_dialog_set_website_label(GTK_ABOUT_DIALOG(dialog), "NiOn source repository");
    gtk_about_dialog_set_copyright(GTK_ABOUT_DIALOG(dialog), "Copyright © 2026 Jeannes Bryan");
    gtk_about_dialog_set_license(GTK_ABOUT_DIALOG(dialog),
        "GNU General Public License v3.0 or later (GPL-3.0-or-later)");
    gtk_about_dialog_set_wrap_license(GTK_ABOUT_DIALOG(dialog), TRUE);
    g_signal_connect(dialog, "activate-link", G_CALLBACK(on_about_activate_link), app);

    const gchar *package_mode = g_getenv("APPIMAGE") ? "AppImage" : "development/native";
    gchar *bridge_info = nion_bridges_active(app)
        ? g_strdup_printf("enabled (%u bridge line%s)", app->bridges->len,
                          app->bridges->len == 1 ? "" : "s")
        : g_strdup("disabled");
    gchar *system_info = g_strdup_printf(
        "NiOn version: %s\n"
        "Author: Jeannes Bryan\n"
        "Repository: %s\n"
        "Package: %s\n"
        "License: GPL-3.0-or-later\n"
        "Status: %s\n\n"
        "Runtime\n"
        "Tor status: %s\n"
        "SOCKS: 127.0.0.1:%u\n"
        "Bridge mode: %s\n\n"
        "Dependencies\n"
        "GTK: %u.%u.%u\n"
        "WebKitGTK: %u.%u.%u\n"
        "libsoup: %u.%u.%u\n"
        "GLib: %u.%u.%u\n"
        "Tor: %s (Expert Bundle %s)\n\n"
        "Stable dependency baseline\n"
        "GTK: %s\n"
        "WebKitGTK: %s\n"
        "GLib: %s\n"
        "C library floor: glibc %s",
        NION_VERSION,
        NION_REPOSITORY_URL,
        package_mode,
        NION_RELEASE_STATUS,
        app->tor_ready ? "connected" : (app->tor_failed ? "error" : "connecting"),
        app->tor_socks_port,
        bridge_info,
        gtk_get_major_version(), gtk_get_minor_version(), gtk_get_micro_version(),
        webkit_get_major_version(), webkit_get_minor_version(), webkit_get_micro_version(),
        soup_get_major_version(), soup_get_minor_version(), soup_get_micro_version(),
        glib_major_version, glib_minor_version, glib_micro_version,
        NION_TOR_DAEMON_VERSION, NION_TOR_BROWSER_BUNDLE_VERSION,
        NION_GTK_TESTED_VERSION, NION_WEBKITGTK_TESTED_VERSION, NION_GLIB_TESTED_VERSION,
        NION_GLIBC_FLOOR);
    g_free(bridge_info);
    gtk_about_dialog_set_system_information(GTK_ABOUT_DIALOG(dialog), system_info);
    g_free(system_info);

    gtk_window_present(GTK_WINDOW(dialog));
}

static GtkWidget *nion_audit_row(const gchar *title, const gchar *status, const gchar *detail)
{
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *name = gtk_label_new(title);
    GtkWidget *state = gtk_label_new(status);
    GtkWidget *description = gtk_label_new(detail);

    gtk_label_set_xalign(GTK_LABEL(name), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(state), 1.0f);
    gtk_widget_set_hexpand(name, TRUE);
    gtk_widget_add_css_class(state,
                             (g_str_equal(status, "LIMITATION") ||
                              g_str_equal(status, "UNSAFE") ||
                              g_str_equal(status, "MISSING"))
                                 ? "warning" : "success");
    gtk_widget_add_css_class(description, "nion-muted");
    gtk_label_set_xalign(GTK_LABEL(description), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(description), TRUE);

    gtk_box_append(GTK_BOX(top), name);
    gtk_box_append(GTK_BOX(top), state);
    gtk_box_append(GTK_BOX(row), top);
    gtk_box_append(GTK_BOX(row), description);
    return row;
}

void action_privacy_audit(GSimpleAction *action, GVariant *parameter, gpointer user_data)
{
    (void)action;
    (void)parameter;
    NionApp *app = user_data;

    GtkWidget *window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(window), "NiOn Privacy & Leak Audit");
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(app->window));
    gtk_window_set_modal(GTK_WINDOW(window), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(window), 620, 620);

    GtkWidget *scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_window_set_child(GTK_WINDOW(window), scroller);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(box, 18);
    gtk_widget_set_margin_bottom(box, 18);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroller), box);

    GtkWidget *heading = gtk_label_new(NULL);
    gchar *heading_markup = g_strdup_printf("<b>Privacy &amp; Leak Audit — NiOn %s</b>", NION_VERSION);
    gtk_label_set_markup(GTK_LABEL(heading), heading_markup);
    g_free(heading_markup);
    gtk_label_set_xalign(GTK_LABEL(heading), 0.0f);
    gtk_box_append(GTK_BOX(box), heading);

    GtkWidget *intro = gtk_label_new(
        "These are NiOn's enforced browser/runtime controls. "
        "They reduce leak surfaces but do not make NiOn equivalent to Tor Browser.");
    gtk_label_set_wrap(GTK_LABEL(intro), TRUE);
    gtk_label_set_xalign(GTK_LABEL(intro), 0.0f);
    gtk_widget_add_css_class(intro, "nion-muted");
    gtk_box_append(GTK_BOX(box), intro);

    if (app->is_private) {
        gboolean ephemeral = app->network_session &&
            webkit_network_session_is_ephemeral(app->network_session);
        gboolean persistent_credentials = app->network_session &&
            webkit_network_session_get_persistent_credential_storage_enabled(app->network_session);

        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Private WebKit session", ephemeral ? "EPHEMERAL" : "UNSAFE",
            "Private Window creation is allowed only with an ephemeral WebKitNetworkSession. Cookies, cache, local storage, IndexedDB and other website data are not backed by NiOn's persistent profile."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Private credentials", persistent_credentials ? "UNSAFE" : "BLOCKED",
            "Persistent WebKit credential storage is disabled for Private Window and verified when the private network session is created."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Session / pinned / zoom persistence", "BLOCKED",
            "Private tabs and pinned state never enter session.ini, and Private Window does not read or write site-zoom.ini."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Private downloads", "MEMORY-ONLY",
            "Download rows, status and source URLs live only for this Private Window. Active partial downloads are cancelled and cleaned on close; completed files explicitly saved by the user remain on disk."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Closed-tab recovery", "MEMORY-ONLY",
            "Ctrl+Shift+T can recover a private tab only while this Private Window is alive. The closed-tab queue is erased when the window closes."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "Bookmarks / search preference", "GLOBAL BY DESIGN",
            "Bookmarks and the selected search engine are intentionally shared with normal NiOn. Adding a bookmark from Private Window therefore creates persistent global data."));
        gtk_box_append(GTK_BOX(box), nion_audit_row(
            "User-exported artifacts", "LIMITATION",
            "Completed downloads, saved/printed files, bookmarks and text explicitly copied to the system clipboard can outlive Private Window because the user exported them outside the ephemeral browser session."));
    }

    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Security level", nion_security_level_label(app->security_level),
        app->security_level == NION_SECURITY_STANDARD
            ? "Standard preserves NiOn's existing hardening and compatibility baseline."
            : (app->security_level == NION_SECURITY_SAFER
                ? "Safer disables JavaScript on plain http:// pages (including .onion over http), keeps it available on https, and blocks page fullscreen and autoplay by default. MediaStream stays permission-gated."
                : "Safest disables JavaScript and MediaStream by default, blocks page fullscreen/autoplay, and permits JavaScript only through explicit per-site exceptions.")));

    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Tor-only proxy", "ENFORCED",
        "WebKit uses a custom SOCKS proxy on a runtime-selected 127.0.0.1:19050-19069 port with no bypass list; HTTP, HTTPS, WS and WSS are explicitly mapped to it."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Bundled Tor runtime", app->tor_binary_path ? "ACTIVE" : "MISSING",
        "NiOn prefers its verified Tor Expert Bundle runtime and does not silently fall back to a system Tor executable."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "DNS prefetching", "BLOCKED",
        "WebKit DNS prefetching is disabled and Tor SafeSocks rejects unsafe SOCKS usage."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "WebRTC peer connections", "BLOCKED",
        app->security_level == NION_SECURITY_SAFEST
            ? "Peer-to-peer WebRTC remains disabled, and Safest also disables MediaStream at the WebKit settings layer."
            : "Peer-to-peer WebRTC remains disabled. MediaStream exists only so camera/microphone requests can reach NiOn's permission gate."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Camera / microphone / geolocation / notifications", "PERMISSION-GATED",
        "The default is Block. A site can receive access only after an explicit Allow temporarily decision for the current NiOn window."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Per-site JavaScript", app->is_private ? "MEMORY-ONLY" : "LOCAL RULES",
        app->is_private
            ? "Private Window JavaScript overrides exist only in memory and disappear with the window. Safest defaults JavaScript off unless the site has an explicit memory-only enable rule."
            : "Per-site JavaScript overrides are stored locally in ~/.config/nion/site-javascript.ini. Standard defaults to enabled; Safer defaults to enabled on https and is forced off on plain http regardless of any rule; Safest defaults to disabled and can persist explicit enable exceptions."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Tracking prevention", app->block_third_party_cookies ? "STRICT COOKIES" : "ITP ENABLED",
        app->block_third_party_cookies
            ? "Strict third-party-cookie blocking is enabled; WebKit ITP is disabled because upstream WebKit supersedes that cookie policy while ITP is active."
            : "WebKit Intelligent Tracking Prevention is enabled on this NetworkSession and handles tracking state/cookie restrictions at engine level."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Autoplay protection", app->is_private ? "MEMORY-ONLY EXCEPTIONS" : "LOCAL EXCEPTIONS",
        app->security_level == NION_SECURITY_STANDARD
            ? (app->is_private
                ? "Audible autoplay is blocked by default while muted autoplay is allowed; per-site Allow exceptions exist only for this Private Window."
                : "Audible autoplay is blocked by default while muted autoplay is allowed. Per-site Allow exceptions are stored in ~/.config/nion/autoplay.ini.")
            : (app->is_private
                ? "Safer/Safest block all autoplay by default; explicit per-site Allow exceptions remain memory-only in this Private Window."
                : "Safer/Safest block all autoplay by default; explicit per-site Allow exceptions are stored in ~/.config/nion/autoplay.ini.")));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Clipboard read", "BLOCKED",
        "JavaScript clipboard access is disabled and permission requests are denied."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "WebGL / WebAudio", "BLOCKED",
        "WebGL and WebAudio are disabled to reduce device/fingerprinting surface."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "External URI handlers", "USER-GESTURE + CONFIRM",
        "HTTP/HTTPS stay inside Tor-routed NiOn. file:, javascript:, data:, blob:, about: and nion: are never handed to the OS. Other schemes require a direct user gesture plus an explicit warning before NiOn asks the desktop to open an external application; that application is outside NiOn's Tor guarantee."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Popup / new-window escape", "USER-GESTURE ONLY",
        "Automatic JavaScript popups remain disabled in WebKit settings, and NiOn additionally rejects NEW_WINDOW_ACTION decisions and ::create callbacks that are not attributed to a direct user gesture. User-clicked target=_blank links continue to open as NiOn tabs."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Local/private network navigation", "BLOCKED",
        "localhost, local/private IP literals, link-local, multicast and common local-name suffixes are rejected."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Tor failure", app->tor_ready ? "ARMED" : "BLOCKED",
        "If Tor is unavailable or exits, NiOn stops active page loads, cancels downloads and disables browsing controls."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "Canvas 2D fingerprinting", "LIMITATION",
        "GPU-accelerated canvas is disabled, but standard Canvas 2D remains available for website compatibility. NiOn does not claim Tor Browser-grade anti-fingerprinting."));
    gtk_box_append(GTK_BOX(box), nion_audit_row(
        "WebSocket", "TOR-PROXIED",
        "WebSocket remains enabled for modern sites. WS/WSS are explicitly assigned to the same Tor SOCKS proxy; use scripts/audit-network.sh for runtime socket verification."));

    GtkWidget *close = gtk_button_new_with_label("Close");
    gtk_widget_set_halign(close, GTK_ALIGN_END);
    g_signal_connect(close, "clicked", G_CALLBACK(on_preferences_cancel_clicked), app);
    gtk_box_append(GTK_BOX(box), close);

    gtk_window_present(GTK_WINDOW(window));
}

void nion_apply_css(void)
{
    const gchar *css =
        ".nion-toolbar { padding: 7px 8px; }"
        ".nion-private-toolbar { border-bottom: 2px solid alpha(currentColor,0.28); }"
        ".nion-toolbar button { min-width: 32px; min-height: 32px; padding: 2px; }"
        ".nion-toolbar entry { min-height: 32px; }"
        ".nion-find-bar { border-top: 1px solid alpha(currentColor,0.10); border-bottom: 1px solid alpha(currentColor,0.10); }"
        ".nion-find-bar button { min-width: 30px; min-height: 30px; padding: 2px; }"
        ".nion-autocomplete { border-bottom: 1px solid alpha(currentColor,0.10); }"
        /* v2.3.5 (T2-7): an international address is marked, and a suspected
         * homograph is marked harder. Colour is never the only signal: the
         * tooltip carries the sentence, because a warning nobody can read is
         * not a warning. */
        ".nion-idn-notice { box-shadow: inset 0 0 0 1px alpha(currentColor,0.35); }"
        ".nion-idn-suspicious { box-shadow: inset 0 0 0 2px #c0392b; font-weight: 700; }"
        /* v2.3.14: the same verdict as a sentence on screen. The border and the
         * tooltip above are still there, but a warning that only appears under
         * the pointer is a warning most people never read. Colour is still not
         * the only signal: the suspicious line also changes the words. */
        ".nion-idn-banner { padding: 7px 12px; font-size: 0.88em; "
        "border-bottom: 1px solid alpha(currentColor,0.12); }"
        ".nion-idn-banner-info { opacity: 0.90; }"
        ".nion-idn-banner-suspicious { background-color: alpha(#c0392b,0.16); "
        "border-bottom: 2px solid #c0392b; font-weight: 700; }"
        /* v2.4.1: the address a hovered link would open. A quiet line above the
         * Tor status, shown only while the pointer is over a link. */
        ".nion-link-preview { padding: 4px 10px; font-size: 0.84em; opacity: 0.82; "
        "border-top: 1px solid alpha(currentColor,0.10); }"
        ".nion-autocomplete row { border-radius: 0; }"
        ".nion-onion-badge { min-width: 54px; padding: 3px 10px; border-radius: 999px; font-weight: 700; }"
        ".nion-site-info-warning { font-weight: 800; }"
        ".nion-site-info-title { font-weight: 800; font-size: 1.08em; }"
        ".nion-site-info-key { opacity: 0.68; font-size: 0.82em; font-weight: 700; }"
        ".nion-site-info-value { font-size: 0.94em; }"
        ".nion-bookmark-active { color: #e5a50a; }"
        ".nion-status { padding: 6px 10px; font-size: 0.84em; font-weight: 600; border-top: 1px solid alpha(currentColor,0.12); }"
        ".nion-status-connected { opacity: 0.92; }"
        ".nion-status-connecting { opacity: 0.78; }"
        ".nion-status-warning { font-weight: 700; }"
        ".nion-status-error { font-weight: 700; }"
        ".nion-progress { margin: 0; padding: 0; }"
        ".nion-progress trough, .nion-progress progress { min-height: 3px; }"
        ".nion-downloads { padding: 8px 10px; border-top: 1px solid alpha(currentColor,0.16); }"
        ".nion-downloads-header { padding: 2px; }"
        ".nion-download-header { font-weight: 700; }"
        ".nion-download-row { padding: 5px 0; }"
        ".nion-download-detail { opacity: 0.72; font-size: 0.88em; }"
        ".nion-muted { opacity: 0.72; }"
        ".nion-tab-label { min-height: 28px; }"
        ".nion-tab-pinned { font-weight: 700; }"
        ".nion-tab-pin { font-size: 0.90em; }"
        ".nion-tab-audio { min-width: 24px; min-height: 24px; padding: 0; }"
        ".nion-tab-close { min-width: 24px; min-height: 24px; padding: 0; }"
        ".nion-new-tab { min-width: 30px; min-height: 30px; padding: 0 5px; margin: 3px 6px; }"
        ".nion-tab-overflow { min-width: 30px; min-height: 30px; padding: 0 5px; margin: 3px 6px; }"
        ".nion-tab-overflow-heading { opacity: 0.7; font-size: 0.88em; }"
        ".nion-tab-overflow-marker { opacity: 0.55; font-family: monospace; }"
        ".nion-tab-overflow-current { font-weight: 700; }"
        "notebook > header { padding: 2px 4px 0; }"
        "notebook > header tab { padding: 3px 5px; }";

    GtkCssProvider *provider = gtk_css_provider_new();
    /* gtk_css_provider_load_from_data() is deprecated from GTK 4.12 onward, but
     * NiOn still supports GTK 4.10, so keep the old call there and use the
     * replacement everywhere it exists. Both parse the same CSS string. */
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css);
#else
    gtk_css_provider_load_from_data(provider, css, -1);
#endif
    GdkDisplay *display = gdk_display_get_default();
    if (display)
        gtk_style_context_add_provider_for_display(display,
                                                   GTK_STYLE_PROVIDER(provider),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

void nion_build_ui(NionApp *app)
{
    app->window = gtk_application_window_new(app->application);
    gtk_window_set_title(GTK_WINDOW(app->window), app->is_private ? "NiOn — Private" : "NiOn");
    gtk_window_set_icon_name(GTK_WINDOW(app->window), NION_APP_ID);
    gtk_window_set_default_size(GTK_WINDOW(app->window), 1100, 760);
    nion_install_actions(app);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_window_set_child(GTK_WINDOW(app->window), root);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    app->toolbar = toolbar;
    gtk_widget_add_css_class(toolbar, "nion-toolbar");
    if (app->is_private)
        gtk_widget_add_css_class(toolbar, "nion-private-toolbar");
    gtk_box_append(GTK_BOX(root), toolbar);

    app->back_button = gtk_button_new_from_icon_name("go-previous-symbolic");
    app->forward_button = gtk_button_new_from_icon_name("go-next-symbolic");
    app->reload_button = gtk_button_new_from_icon_name("view-refresh-symbolic");
    app->home_button = gtk_button_new_from_icon_name("go-home-symbolic");
    app->onion_button = gtk_button_new();
    {
        GtkWidget *onion_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        GtkWidget *onion_mark = gtk_drawing_area_new();
        gtk_widget_set_size_request(onion_mark, 14, 14);
        gtk_widget_set_valign(onion_mark, GTK_ALIGN_CENTER);
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(onion_mark), draw_onion_mark, NULL, NULL);
        gtk_widget_set_tooltip_text(onion_mark, "Tor onion service");
        gtk_box_append(GTK_BOX(onion_box), onion_mark);
        gtk_box_append(GTK_BOX(onion_box), gtk_label_new("Onion"));
        gtk_button_set_child(GTK_BUTTON(app->onion_button), onion_box);
    }
    gtk_widget_add_css_class(app->onion_button, "nion-onion-badge");
    gtk_widget_set_visible(app->onion_button, FALSE);

    /* Use a transient window instead of a GtkPopover. Overlay popovers above
     * an accelerated WebKitGTK view can flicker badly on lightweight X11 WMs.
     * A separate transient window avoids that compositing path completely. */
    app->site_info_button = gtk_button_new();
    app->site_info_icon = gtk_image_new_from_icon_name("dialog-information-symbolic");
    gtk_button_set_child(GTK_BUTTON(app->site_info_button), app->site_info_icon);
    gtk_widget_add_css_class(app->site_info_button, "flat");
    gtk_widget_set_sensitive(app->site_info_button, FALSE);

    app->site_info_window = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(app->site_info_window), "Site Information — NiOn");
    gtk_window_set_transient_for(GTK_WINDOW(app->site_info_window), GTK_WINDOW(app->window));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(app->site_info_window), TRUE);
    /* Keep Site Information usable on small laptop displays.  The content
     * grows as protections are added, so never let its natural height force
     * the transient window beyond the screen.  GtkScrolledWindow owns the
     * viewport and begins scrolling once the compact content height is hit. */
    gtk_window_set_resizable(GTK_WINDOW(app->site_info_window), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(app->site_info_window), 420, 500);
    GtkWidget *site_info_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(site_info_scroller),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(site_info_scroller), 360);
    gtk_scrolled_window_set_max_content_width(GTK_SCROLLED_WINDOW(site_info_scroller), 420);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(site_info_scroller), FALSE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(site_info_scroller), 280);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(site_info_scroller), 480);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(site_info_scroller), FALSE);
    gtk_widget_set_hexpand(site_info_scroller, TRUE);
    gtk_widget_set_vexpand(site_info_scroller, TRUE);

    GtkWidget *site_info_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(site_info_box, 14);
    gtk_widget_set_margin_bottom(site_info_box, 14);
    gtk_widget_set_margin_start(site_info_box, 14);
    gtk_widget_set_margin_end(site_info_box, 14);
    /* Let the scrolled viewport determine width; do not impose an additional
     * child request that can combine with margins into a wider toplevel. */
    gtk_widget_set_size_request(site_info_box, -1, -1);

    app->site_info_title_label = gtk_label_new("Site information");
    gtk_label_set_xalign(GTK_LABEL(app->site_info_title_label), 0.0f);
    gtk_widget_add_css_class(app->site_info_title_label, "nion-site-info-title");
    gtk_box_append(GTK_BOX(site_info_box), app->site_info_title_label);
    gtk_box_append(GTK_BOX(site_info_box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Host", &app->site_info_host_label));
    /* v2.3.5 (T2-7): only appears for an international or encoded address, so a
     * normal page shows the same panel as before. */
    app->site_info_idn_row = nion_site_info_row("Address name", &app->site_info_idn_label);
    gtk_widget_set_visible(app->site_info_idn_row, FALSE);
    gtk_box_append(GTK_BOX(site_info_box), app->site_info_idn_row);
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Connection", &app->site_info_connection_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Route", &app->site_info_route_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Mixed content", &app->site_info_mixed_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Tracking protection", &app->site_info_tracking_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Security level", &app->site_info_security_label));
    /* v2.3.14: what this page asked for while loading. The summary line carries
     * the counts; the line under it names the other hosts, because "3 from 2
     * other hosts" is only useful if the user can see which. */
    {
        GtkWidget *resources_row =
            nion_site_info_row("Page resources", &app->site_info_resources_label);
        GtkWidget *detail = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(detail), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(detail), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(detail), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_width_chars(GTK_LABEL(detail), 1);
        gtk_label_set_max_width_chars(GTK_LABEL(detail), 48);
        gtk_widget_add_css_class(detail, "nion-muted");
        app->site_info_resources_detail_label = detail;
        gtk_box_append(GTK_BOX(resources_row), detail);
        gtk_box_append(GTK_BOX(site_info_box), resources_row);
    }

    gtk_box_append(GTK_BOX(site_info_box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *content_blocking_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *content_blocking_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *content_blocking_title = gtk_label_new("Content blocking");
    app->site_info_content_blocking_status_label = gtk_label_new("Initializing bundled filter…");
    gtk_label_set_xalign(GTK_LABEL(content_blocking_title), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(app->site_info_content_blocking_status_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(app->site_info_content_blocking_status_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(app->site_info_content_blocking_status_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(app->site_info_content_blocking_status_label), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(app->site_info_content_blocking_status_label), 42);
    gtk_widget_add_css_class(content_blocking_title, "nion-site-info-key");
    gtk_widget_add_css_class(app->site_info_content_blocking_status_label, "nion-site-info-value");
    gtk_widget_set_hexpand(content_blocking_text, TRUE);
    gtk_box_append(GTK_BOX(content_blocking_text), content_blocking_title);
    gtk_box_append(GTK_BOX(content_blocking_text), app->site_info_content_blocking_status_label);
    app->site_info_content_blocking_switch = gtk_switch_new();
    gtk_widget_set_valign(app->site_info_content_blocking_switch, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(content_blocking_row), content_blocking_text);
    gtk_box_append(GTK_BOX(content_blocking_row), app->site_info_content_blocking_switch);
    gtk_box_append(GTK_BOX(site_info_box), content_blocking_row);
    g_signal_connect(app->site_info_content_blocking_switch, "notify::active",
                     G_CALLBACK(on_site_content_blocking_switch_notify), app);

    GtkWidget *javascript_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *javascript_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *javascript_title = gtk_label_new("JavaScript");
    app->site_info_javascript_status_label = gtk_label_new("Enabled");
    gtk_label_set_xalign(GTK_LABEL(javascript_title), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(app->site_info_javascript_status_label), 0.0f);
    gtk_widget_add_css_class(javascript_title, "nion-site-info-key");
    gtk_label_set_wrap(GTK_LABEL(app->site_info_javascript_status_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(app->site_info_javascript_status_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(app->site_info_javascript_status_label), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(app->site_info_javascript_status_label), 42);
    gtk_widget_add_css_class(app->site_info_javascript_status_label, "nion-site-info-value");
    gtk_widget_set_hexpand(javascript_text, TRUE);
    gtk_box_append(GTK_BOX(javascript_text), javascript_title);
    gtk_box_append(GTK_BOX(javascript_text), app->site_info_javascript_status_label);
    app->site_info_javascript_switch = gtk_switch_new();
    gtk_widget_set_valign(app->site_info_javascript_switch, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(javascript_row), javascript_text);
    gtk_box_append(GTK_BOX(javascript_row), app->site_info_javascript_switch);
    gtk_box_append(GTK_BOX(site_info_box), javascript_row);
    g_signal_connect(app->site_info_javascript_switch, "notify::active",
                     G_CALLBACK(on_site_javascript_switch_notify), app);

    GtkWidget *autoplay_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *autoplay_text = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *autoplay_title = gtk_label_new("Allow autoplay for this site");
    app->site_info_autoplay_status_label = gtk_label_new("Audible autoplay blocked; muted autoplay allowed");
    gtk_label_set_xalign(GTK_LABEL(autoplay_title), 0.0f);
    gtk_label_set_xalign(GTK_LABEL(app->site_info_autoplay_status_label), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(app->site_info_autoplay_status_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(app->site_info_autoplay_status_label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(app->site_info_autoplay_status_label), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(app->site_info_autoplay_status_label), 42);
    gtk_widget_add_css_class(autoplay_title, "nion-site-info-key");
    gtk_widget_add_css_class(app->site_info_autoplay_status_label, "nion-site-info-value");
    gtk_widget_set_hexpand(autoplay_text, TRUE);
    gtk_box_append(GTK_BOX(autoplay_text), autoplay_title);
    gtk_box_append(GTK_BOX(autoplay_text), app->site_info_autoplay_status_label);
    app->site_info_autoplay_switch = gtk_switch_new();
    gtk_widget_set_valign(app->site_info_autoplay_switch, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(autoplay_row), autoplay_text);
    gtk_box_append(GTK_BOX(autoplay_row), app->site_info_autoplay_switch);
    gtk_box_append(GTK_BOX(site_info_box), autoplay_row);
    g_signal_connect(app->site_info_autoplay_switch, "notify::active",
                     G_CALLBACK(on_site_autoplay_switch_notify), app);

    GtkWidget *permissions_title = gtk_label_new("Temporary site permissions");
    gtk_label_set_xalign(GTK_LABEL(permissions_title), 0.0f);
    gtk_widget_add_css_class(permissions_title, "nion-site-info-title");
    gtk_box_append(GTK_BOX(site_info_box), permissions_title);
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Camera", &app->site_info_camera_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Microphone", &app->site_info_microphone_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Location", &app->site_info_geolocation_label));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Notifications", &app->site_info_notifications_label));
    app->site_info_permissions_reset_button = gtk_button_new_with_label("Reset temporary permissions");
    gtk_widget_set_halign(app->site_info_permissions_reset_button, GTK_ALIGN_START);
    gtk_widget_set_sensitive(app->site_info_permissions_reset_button, FALSE);
    g_signal_connect(app->site_info_permissions_reset_button, "clicked",
                     G_CALLBACK(on_site_permissions_reset_clicked), app);
    gtk_box_append(GTK_BOX(site_info_box), app->site_info_permissions_reset_button);

    app->site_info_forget_button = gtk_button_new_with_label("Forget This Site…");
    gtk_widget_set_halign(app->site_info_forget_button, GTK_ALIGN_START);
    gtk_widget_add_css_class(app->site_info_forget_button, "destructive-action");
    gtk_widget_set_sensitive(app->site_info_forget_button, FALSE);
    g_signal_connect(app->site_info_forget_button, "clicked",
                     G_CALLBACK(on_site_forget_clicked), app);
    gtk_box_append(GTK_BOX(site_info_box), app->site_info_forget_button);

    gtk_box_append(GTK_BOX(site_info_box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    gtk_box_append(GTK_BOX(site_info_box), nion_site_info_row("Address", &app->site_info_uri_label));
    gtk_label_set_selectable(GTK_LABEL(app->site_info_uri_label), TRUE);
    gtk_label_set_wrap(GTK_LABEL(app->site_info_uri_label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(app->site_info_uri_label), PANGO_WRAP_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(app->site_info_uri_label), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(app->site_info_uri_label), 48);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(site_info_scroller), site_info_box);
    gtk_window_set_child(GTK_WINDOW(app->site_info_window), site_info_scroller);
    g_signal_connect(app->site_info_window, "close-request",
                     G_CALLBACK(on_site_info_window_close_request), app);
    g_signal_connect(app->site_info_button, "clicked",
                     G_CALLBACK(on_site_info_button_clicked), app);

    app->address = gtk_entry_new();
    app->bookmark_button = gtk_button_new_from_icon_name("non-starred-symbolic");
    gtk_widget_add_css_class(app->bookmark_button, "flat");
    gtk_widget_set_sensitive(app->bookmark_button, FALSE);
    app->new_tab_button = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_add_css_class(app->new_tab_button, "flat");
    gtk_widget_add_css_class(app->new_tab_button, "nion-new-tab");
    app->menu_button = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(app->menu_button), "open-menu-symbolic");

    GMenu *menu = g_menu_new();
    g_menu_append(menu, "New Private Window", "win.private-window");
    g_menu_append(menu, "New Identity", "win.new-identity");
    g_menu_append(menu, "Bridges (Censorship Circumvention)…", "win.bridges");
    /* v2.4.0 #8: keys for onion services that require authorization. */
    g_menu_append(menu, "Import Onion Client Key…", "win.import-onion-key");
    g_menu_append(menu, "Find in Page", "win.find");
    g_menu_append(menu, "Reader Mode", "win.reader-mode");
    /* v2.4.0 #4: Reader typography lives in a submenu, next to the toggle it
     * modifies. No new dialog, and no accelerators to learn. */
    GMenu *reader_menu = g_menu_new();
    g_menu_append(reader_menu, "Larger Text", "win.reader-font-larger");
    g_menu_append(reader_menu, "Smaller Text", "win.reader-font-smaller");
    g_menu_append(reader_menu, "Wider Column", "win.reader-measure-wider");
    g_menu_append(reader_menu, "Narrower Column", "win.reader-measure-narrower");
    GMenu *reader_theme_menu = g_menu_new();
    g_menu_append(reader_theme_menu, "Light", "win.reader-theme-light");
    g_menu_append(reader_theme_menu, "Dark", "win.reader-theme-dark");
    g_menu_append(reader_theme_menu, "Sepia", "win.reader-theme-sepia");
    g_menu_append_submenu(reader_menu, "Theme", G_MENU_MODEL(reader_theme_menu));
    g_object_unref(reader_theme_menu);
    g_menu_append_submenu(menu, "Reader Text", G_MENU_MODEL(reader_menu));
    g_object_unref(reader_menu);
    /* v2.4.0 #6: named tab groups. */
    g_menu_append(menu, "Save Tabs as Group…", "win.save-tab-group");
    g_menu_append(menu, "Open Tab Group…", "win.open-tab-groups");
    g_menu_append(menu, "Reload Without Cache", "win.hard-reload");
    GMenu *zoom_menu = g_menu_new();
    g_menu_append(zoom_menu, "Zoom In", "win.zoom-in");
    g_menu_append(zoom_menu, "Zoom Out", "win.zoom-out");
    g_menu_append(zoom_menu, "Reset Zoom", "win.zoom-reset");
    g_menu_append_submenu(menu, "Zoom", G_MENU_MODEL(zoom_menu));
    g_object_unref(zoom_menu);
    g_menu_append(menu, "Fullscreen", "win.fullscreen");
    g_menu_append(menu, "Print / Save as PDF…", "win.print");
    g_menu_append(menu, "Bookmarks", "win.bookmarks");
    /* A Private Window keeps no history or reading list, so it gets neither
     * entry: an item that could only ever be empty, or worse could show the
     * normal window's trail, is not an offer worth making. */
    if (!app->is_private) {
        /* v2.3.9: no shortcut text in the label. GtkMenuButton shows the
         * accelerator registered for the action in its own column, so spelling
         * it out here printed every shortcut twice ("History (Ctrl+H)" beside
         * "Ctrl+H"). The accelerator stays the single source of truth. */
        g_menu_append(menu, "History", "win.history");
        g_menu_append(menu, "Save for Later", "win.save-for-later");
        g_menu_append(menu, "Reading List", "win.reading-list");
    }
    /* v2.3.7 (T2-10): per tab, so it is offered in every window including a
     * private one. The label follows the current tab's state, and says so
     * plainly when the feature cannot work. */
    if (nion_data_saver_has_failed(app)) {
        g_menu_append(menu, "Data Saver — unavailable", "win.data-saver");
    } else {
        /* The menu is built while the window is still being assembled, so the
         * notebook may not exist yet. Asking nion_current_tab() here without
         * checking produced a real Gtk-CRITICAL (gtk_notebook_get_current_page
         * on a widget that is not a notebook). */
        NionTab *current = (app->notebook && GTK_IS_NOTEBOOK(app->notebook))
                               ? nion_current_tab(app)
                               : NULL;
        g_menu_append(menu,
                      (current && nion_data_saver_is_on(current))
                          /* v2.3.9: the accelerator column already shows the
                           * shortcut, so it is not repeated here either. */
                          ? "Data Saver for this tab: on"
                          : "Data Saver for this tab: off",
                      "win.data-saver");
    }
    /* v2.3.11: the automatic sweep waits five minutes, so offer the same
     * operation on demand. It is offered in every window because a private
     * window holds pages in memory just like any other. */
    g_menu_append(menu, "Free Memory Now", "win.free-memory");
    g_menu_append(menu, app->is_private ? "Private Downloads" : "Downloads", "win.downloads");
    g_menu_append(menu, "HTTPS-only", "win.https-only");
    g_menu_append(menu, "Preferences", "win.preferences");
    g_menu_append(menu, "Privacy & Leak Audit", "win.privacy-audit");
    g_menu_append(menu, "Clear Data for This Site…", "win.clear-site-data");
    g_menu_append(menu, "Forget This Site…", "win.forget-site");
    g_menu_append(menu, "Browsing Data…", "win.clear-data");
    g_menu_append(menu, "Keyboard Shortcuts", "win.shortcuts");
    g_menu_append(menu, "About NiOn", "win.about");
    g_menu_append(menu, app->is_private ? "Close Private Window" : "Exit", "win.exit");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(app->menu_button), G_MENU_MODEL(menu));
    g_object_unref(menu);

    gtk_widget_set_tooltip_text(app->back_button, "Back");
    gtk_widget_set_tooltip_text(app->forward_button, "Forward");
    gtk_widget_set_tooltip_text(app->reload_button, "Reload");
    gtk_widget_set_tooltip_text(app->home_button, "Home / blank tab");
    gtk_widget_set_tooltip_text(app->onion_button, "Open advertised Onion-Location in a new tab");
    gtk_widget_set_tooltip_text(app->site_info_button, "No website connection information");
    gtk_widget_set_tooltip_text(app->bookmark_button, "This page cannot be bookmarked");
    gtk_widget_set_tooltip_text(app->new_tab_button, "New tab");
    gtk_widget_set_tooltip_text(app->menu_button, "NiOn menu");
    gtk_widget_add_css_class(app->back_button, "flat");
    gtk_widget_add_css_class(app->forward_button, "flat");
    gtk_widget_add_css_class(app->reload_button, "flat");
    gtk_widget_add_css_class(app->home_button, "flat");
    gtk_widget_add_css_class(app->menu_button, "flat");
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->address), "Enter URL, .onion address, or search");
    gtk_widget_set_hexpand(app->address, TRUE);

    gtk_box_append(GTK_BOX(toolbar), app->back_button);
    gtk_box_append(GTK_BOX(toolbar), app->forward_button);
    gtk_box_append(GTK_BOX(toolbar), app->reload_button);
    gtk_box_append(GTK_BOX(toolbar), app->home_button);
    gtk_box_append(GTK_BOX(toolbar), app->onion_button);
    gtk_box_append(GTK_BOX(toolbar), app->site_info_button);
    gtk_box_append(GTK_BOX(toolbar), app->address);
    gtk_box_append(GTK_BOX(toolbar), app->bookmark_button);
    gtk_box_append(GTK_BOX(toolbar), app->menu_button);

    /* Address bar autocomplete (v2.3.1). Placed directly under the toolbar and
     * collapsed by default, so the page keeps its full height until the user
     * actually types something the list can complete. */
    app->autocomplete_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(app->autocomplete_revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(app->autocomplete_revealer), 120);
    /* The revealer stays visible and mapped; with reveal-child FALSE it asks
     * for no space. Hiding the widget itself would make it impossible for the
     * list to ever appear again. */
    gtk_revealer_set_reveal_child(GTK_REVEALER(app->autocomplete_revealer), FALSE);
    app->autocomplete_scroller = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(app->autocomplete_scroller),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    /* Natural height with a ceiling: a long list scrolls instead of pushing
     * the page out of the way. */
    gtk_scrolled_window_set_propagate_natural_height(
        GTK_SCROLLED_WINDOW(app->autocomplete_scroller), TRUE);
    gtk_scrolled_window_set_max_content_height(
        GTK_SCROLLED_WINDOW(app->autocomplete_scroller), 210);
    app->autocomplete_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(app->autocomplete_list),
                                    GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(app->autocomplete_list), TRUE);
    gtk_widget_add_css_class(app->autocomplete_list, "nion-autocomplete");
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(app->autocomplete_scroller),
                                  app->autocomplete_list);
    gtk_revealer_set_child(GTK_REVEALER(app->autocomplete_revealer),
                           app->autocomplete_scroller);
    gtk_box_append(GTK_BOX(root), app->autocomplete_revealer);
    gtk_box_reorder_child_after(GTK_BOX(root), app->autocomplete_revealer, toolbar);

    app->find_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(app->find_bar, "nion-find-bar");
    gtk_widget_set_margin_top(app->find_bar, 4);
    gtk_widget_set_margin_bottom(app->find_bar, 4);
    gtk_widget_set_margin_start(app->find_bar, 8);
    gtk_widget_set_margin_end(app->find_bar, 8);
    app->find_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app->find_entry), "Find in page");
    gtk_widget_set_hexpand(app->find_entry, TRUE);
    app->find_match_label = gtk_label_new("");
    gtk_widget_add_css_class(app->find_match_label, "nion-muted");
    app->find_prev_button = gtk_button_new_from_icon_name("go-up-symbolic");
    app->find_next_button = gtk_button_new_from_icon_name("go-down-symbolic");
    app->find_close_button = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_set_tooltip_text(app->find_prev_button, "Previous match (Shift+Enter)");
    gtk_widget_set_tooltip_text(app->find_next_button, "Next match (Enter)");
    gtk_widget_set_tooltip_text(app->find_close_button, "Close find bar (Esc)");
    gtk_box_append(GTK_BOX(app->find_bar), app->find_entry);
    gtk_box_append(GTK_BOX(app->find_bar), app->find_match_label);
    gtk_box_append(GTK_BOX(app->find_bar), app->find_prev_button);
    gtk_box_append(GTK_BOX(app->find_bar), app->find_next_button);
    gtk_box_append(GTK_BOX(app->find_bar), app->find_close_button);
    gtk_widget_set_visible(app->find_bar, FALSE);
    gtk_box_append(GTK_BOX(root), app->find_bar);

    /* v2.3.14: one line under the toolbar that states where an international or
     * imitating name actually goes. It stays hidden for an ordinary ASCII host,
     * so ordinary browsing looks exactly as it did before. */
    app->idn_banner = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(app->idn_banner), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(app->idn_banner), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(app->idn_banner, "nion-idn-banner");
    gtk_widget_set_visible(app->idn_banner, FALSE);
    gtk_box_append(GTK_BOX(root), app->idn_banner);

    GtkEventController *find_keys = gtk_event_controller_key_new();
    g_signal_connect(find_keys, "key-pressed", G_CALLBACK(on_find_key_pressed), app);
    gtk_widget_add_controller(app->find_entry, find_keys);
    g_signal_connect(app->find_entry, "changed", G_CALLBACK(on_find_entry_changed), app);
    g_signal_connect(app->find_prev_button, "clicked", G_CALLBACK(on_find_prev_clicked), app);
    g_signal_connect(app->find_next_button, "clicked", G_CALLBACK(on_find_next_clicked), app);
    g_signal_connect(app->find_close_button, "clicked", G_CALLBACK(on_find_close_clicked), app);

    app->progress_bar = gtk_progress_bar_new();
    gtk_widget_add_css_class(app->progress_bar, "nion-progress");
    gtk_widget_set_visible(app->progress_bar, FALSE);
    gtk_box_append(GTK_BOX(root), app->progress_bar);

    app->notebook = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(app->notebook), TRUE);
    /* gtk_notebook_set_action_widget() owns a single slot per pack type: a
     * second call replaces the first widget, which is then unparented and
     * destroyed (the overflow button was freed this way and popped up nothing).
     * Both controls therefore share one container. */
    GtkWidget *tab_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(tab_actions, "nion-tab-actions");
    gtk_box_append(GTK_BOX(tab_actions), nion_build_tab_overflow_button(app));
    gtk_box_append(GTK_BOX(tab_actions), app->new_tab_button);
    gtk_notebook_set_action_widget(GTK_NOTEBOOK(app->notebook), tab_actions, GTK_PACK_END);
    gtk_widget_set_vexpand(app->notebook, TRUE);
    gtk_box_append(GTK_BOX(root), app->notebook);

    nion_build_downloads_window(app);

    /* v2.4.1: the address of the link under the pointer. Hidden until a link is
     * hovered; a separate label so the Tor status line above stays truthful. */
    app->link_preview = gtk_label_new(NULL);
    gtk_label_set_xalign(GTK_LABEL(app->link_preview), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(app->link_preview), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_add_css_class(app->link_preview, "nion-link-preview");
    gtk_widget_set_visible(app->link_preview, FALSE);
    gtk_box_append(GTK_BOX(root), app->link_preview);

    app->status_label = gtk_label_new("○ CONNECTING TO TOR… 0%");
    gtk_label_set_xalign(GTK_LABEL(app->status_label), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(app->status_label), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class(app->status_label, "nion-status");
    gtk_widget_add_css_class(app->status_label, "nion-status-connecting");
    gtk_widget_set_tooltip_text(app->status_label, "NiOn blocks browsing unless its Tor runtime is connected.");
    gtk_box_append(GTK_BOX(root), app->status_label);

    g_signal_connect(app->address, "activate", G_CALLBACK(on_address_activate), app);

    /* Autocomplete wiring (v2.3.1): a keystroke rebuilds the list, Down moves
     * into it, Up leaves it, Escape dismisses it, and a click on the page
     * dismisses it too. */
    g_signal_connect(app->address, "changed", G_CALLBACK(on_autocomplete_entry_changed), app);
    g_signal_connect(app->address, "changed", G_CALLBACK(on_address_changed_idn), app);
    GtkEventController *address_keys = gtk_event_controller_key_new();
    g_signal_connect(address_keys, "key-pressed",
                     G_CALLBACK(on_autocomplete_address_key), app);
    gtk_widget_add_controller(app->address, address_keys);
    GtkEventController *list_keys = gtk_event_controller_key_new();
    g_signal_connect(list_keys, "key-pressed",
                     G_CALLBACK(on_autocomplete_list_key), app);
    gtk_widget_add_controller(app->autocomplete_list, list_keys);
    g_signal_connect(app->autocomplete_list, "row-activated",
                     G_CALLBACK(on_autocomplete_row_activated), app);
    GtkGesture *page_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(page_click), GDK_BUTTON_PRIMARY);
    /* Capture phase: a WebKitWebView handles (and claims) its own button
     * events, so a bubbling gesture on the notebook would never be told about
     * a click that landed on the page itself. */
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(page_click),
                                              GTK_PHASE_CAPTURE);
    g_signal_connect(page_click, "released", G_CALLBACK(on_autocomplete_page_click), app);
    gtk_widget_add_controller(app->notebook, GTK_EVENT_CONTROLLER(page_click));
    g_signal_connect(app->back_button, "clicked", G_CALLBACK(on_back_clicked), app);
    g_signal_connect(app->forward_button, "clicked", G_CALLBACK(on_forward_clicked), app);
    g_signal_connect(app->reload_button, "clicked", G_CALLBACK(on_reload_clicked), app);
    g_signal_connect(app->home_button, "clicked", G_CALLBACK(on_home_clicked), app);
    g_signal_connect(app->onion_button, "clicked", G_CALLBACK(on_onion_button_clicked), app);
    g_signal_connect(app->bookmark_button, "clicked", G_CALLBACK(on_bookmark_toolbar_clicked), app);
    g_signal_connect(app->new_tab_button, "clicked", G_CALLBACK(on_new_tab_clicked), app);
    g_signal_connect(app->notebook, "switch-page", G_CALLBACK(on_notebook_switch_page), app);
    g_signal_connect(app->notebook, "page-reordered", G_CALLBACK(on_notebook_page_reordered), app);
    if (!app->discard_sweep_source_id) {
        app->discard_sweep_source_id =
            g_timeout_add(NION_TAB_DISCARD_POLL_MS, on_discard_sweep_tick, app);
    }
    g_signal_connect(app->window, "close-request", G_CALLBACK(on_window_close_request), app);
    g_signal_connect(app->window, "notify::fullscreened", G_CALLBACK(on_window_fullscreen_notify), app);

    if (app->is_private || !nion_restore_saved_session(app))
        nion_new_tab(app, NULL, TRUE);

    /* Mark the live session dirty immediately. A graceful close writes it
     * back with clean-shutdown=true; a crash leaves the most recent dirty
     * snapshot available for recovery. */
    nion_save_session(app, FALSE);
    nion_update_controls(app);
    gtk_window_present(GTK_WINDOW(app->window));
    if (app->crash_recovery_decision_pending)
        nion_show_crash_recovery_prompt(app);
}
