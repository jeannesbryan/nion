/* Copyright (C) 2026 Jeannes Bryan */

/* WebKitWebView signal handlers (extracted from src/main.c, Phase 5b,
 * NiOn 2.0.0).

 * UI/navigation operations go through registered callbacks (see webview.h)
 * so this module never calls into main.c code directly.  The webview
 * creation hub (nion_new_tab_internal) still lives in main.c. */

#include "config.h"
#include "webview.h"
#include "types.h"
#include "navigation.h"
#include "per-site.h"
#include "content-filter.h"
#include "load-error.h"
#include "session.h"
#include "tabs.h"
#include "scroll.h"
#include "history.h"
#include "tor-core.h"
#include "data-saver.h"
#include "util.h"
#include "page-resources.h"
#include <gtk/gtk.h>
#include <webkit/webkit.h>
#include <glib.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static NionWebviewCallbacks s_webview_callbacks;

void nion_webview_set_callbacks(const NionWebviewCallbacks *callbacks)
{
    if (callbacks)
        s_webview_callbacks = *callbacks;
}

static NionTab * nion_new_tab_internal(NionApp *app,
                              const gchar *uri,
                              gboolean select,
                              WebKitWebView *related_view)
{
    return s_webview_callbacks.new_tab_internal ? s_webview_callbacks.new_tab_internal(app, uri, select, related_view) : NULL;
}

static NionTab * nion_current_tab(NionApp *app)
{
    return s_webview_callbacks.current_tab ? s_webview_callbacks.current_tab(app) : NULL;
}

static void nion_set_status(NionApp *app, const gchar *text)
{
    if (s_webview_callbacks.set_status) s_webview_callbacks.set_status(app, text);
}

static void nion_update_controls(NionApp *app)
{
    if (s_webview_callbacks.update_controls) s_webview_callbacks.update_controls(app);
}

static void nion_set_address_text(NionApp *app, const gchar *text)
{
    if (s_webview_callbacks.set_address_text) s_webview_callbacks.set_address_text(app, text);
}

static void nion_link_preview(NionApp *app, const gchar *uri)
{
    if (s_webview_callbacks.set_link_preview) s_webview_callbacks.set_link_preview(app, uri);
}

static void nion_load_home(NionTab *tab)
{
    if (s_webview_callbacks.load_home) s_webview_callbacks.load_home(tab);
}

static void nion_update_window_title(NionApp *app, NionTab *tab)
{
    if (s_webview_callbacks.update_window_title) s_webview_callbacks.update_window_title(app, tab);
}

static void nion_update_progress(NionApp *app, NionTab *tab)
{
    if (s_webview_callbacks.update_progress) s_webview_callbacks.update_progress(app, tab);
}

static void nion_update_site_info(NionApp *app)
{
    if (s_webview_callbacks.update_site_info) s_webview_callbacks.update_site_info(app);
}

static void nion_update_bookmark_button(NionApp *app)
{
    if (s_webview_callbacks.update_bookmark_button) s_webview_callbacks.update_bookmark_button(app);
}

static void nion_clear_retry(NionTab *tab)
{
    if (s_webview_callbacks.clear_retry) s_webview_callbacks.clear_retry(tab);
}

static void nion_reload_crashed_tab(NionTab *tab)
{
    if (s_webview_callbacks.reload_crashed_tab) s_webview_callbacks.reload_crashed_tab(tab);
}

static void nion_request_new_identity(NionApp *app)
{
    if (s_webview_callbacks.request_new_identity) s_webview_callbacks.request_new_identity(app);
}

static gchar * nion_tab_fallback_title(NionTab *tab)
{
    return s_webview_callbacks.tab_fallback_title ? s_webview_callbacks.tab_fallback_title(tab) : NULL;
}

static gboolean nion_tab_has_mixed_content(const NionTab *tab)
{
    return s_webview_callbacks.tab_has_mixed_content ? s_webview_callbacks.tab_has_mixed_content(tab) : FALSE;
}

/* NION_TAB_DEBUG=1 NION_DEBUG_FILE=<path> writes the load sequence and the
 * exact error domain/code of a load failure straight to a file. Neither stdout
 * nor stderr can be used for this: both are block buffered once they leave a
 * terminal, so a live log showed nothing while the interesting event happened,
 * and the buffered copy was lost when the window was killed. */
static void nion_load_debug_log(const gchar *fmt, ...)
{
    if (!g_getenv("NION_TAB_DEBUG"))
        return;

    const gchar *path = g_getenv("NION_DEBUG_FILE");
    if (!path || !*path)
        return;

    FILE *file = fopen(path, "a");
    if (!file)
        return;

    va_list args;
    va_start(args, fmt);
    vfprintf(file, fmt, args);
    va_end(args);
    fflush(file);
    fclose(file);
}

static void nion_show_error_page(NionTab *tab,
                              const gchar *category,
                              const gchar *heading,
                              const gchar *detail,
                              const gchar *failing_uri,
                              gboolean preserve_failing_uri)
{
    if (s_webview_callbacks.show_error_page) s_webview_callbacks.show_error_page(tab, category, heading, detail, failing_uri, preserve_failing_uri);
}

static void nion_detect_onion_location(NionTab *tab)
{
    if (s_webview_callbacks.detect_onion_location) s_webview_callbacks.detect_onion_location(tab);
}

static void nion_set_onion_location(NionTab *tab, const gchar *candidate)
{
    if (s_webview_callbacks.set_onion_location) s_webview_callbacks.set_onion_location(tab, candidate);
}

static gchar * nion_http_origin_key(const gchar *uri)
{
    return s_webview_callbacks.http_origin_key ? s_webview_callbacks.http_origin_key(uri) : NULL;
}

static void nion_close_http_warning(NionTab *tab)
{
    if (s_webview_callbacks.close_http_warning) s_webview_callbacks.close_http_warning(tab);
}

static void nion_show_http_warning(NionTab *tab, const gchar *uri)
{
    if (s_webview_callbacks.show_http_warning) s_webview_callbacks.show_http_warning(tab, uri);
}

static void nion_show_external_protocol_prompt(NionTab *tab,
                                   const gchar *uri,
                                   const gchar *scheme)
{
    if (s_webview_callbacks.show_external_protocol_prompt) s_webview_callbacks.show_external_protocol_prompt(tab, uri, scheme);
}

/* ---- Signal handlers (source order preserved) ---- */

static const gchar *nion_web_process_reason_text(WebKitWebProcessTerminationReason reason)
{
    switch (reason) {
    case WEBKIT_WEB_PROCESS_CRASHED:
        return "The WebKit web process for this tab crashed.";
    case WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT:
        return "The WebKit web process was stopped after exceeding its memory limit.";
    case WEBKIT_WEB_PROCESS_TERMINATED_BY_API:
        return "The WebKit web process was terminated.";
    default:
        return "The WebKit web process ended unexpectedly.";
    }
}

static gchar *nion_web_process_recovery_html(WebKitWebProcessTerminationReason reason,
                                              const gchar *uri)
{
    gchar *safe_reason = g_markup_escape_text(nion_web_process_reason_text(reason), -1);
    gchar *safe_uri = g_markup_escape_text(uri ? uri : "", -1);
    gchar *html = g_strdup_printf(
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<meta name='color-scheme' content='light dark'><title>Tab crashed — NiOn</title>"
        "<style>:root{color-scheme:light dark;--bg:#f5f5f5;--card:#fff;--fg:#171717;--muted:#666;--border:#d9d9d9;--soft:#ededed}"
        "@media(prefers-color-scheme:dark){:root{--bg:#101010;--card:#181818;--fg:#eee;--muted:#aaa;--border:#333;--soft:#222}}"
        "*{box-sizing:border-box}html,body{height:100%%;margin:0;font-family:system-ui,sans-serif}"
        "body{display:grid;place-items:center;background:var(--bg);color:var(--fg);padding:24px}"
        "main{width:min(680px,100%%);border:1px solid var(--border);background:var(--card);border-radius:14px;padding:24px}"
        ".tag{text-transform:uppercase;letter-spacing:.08em;font-size:.72rem;color:var(--muted);font-weight:700}"
        "h1{font-size:1.8rem;margin:.55rem 0 1rem}p{line-height:1.6;color:var(--muted)}"
        "code{display:block;overflow-wrap:anywhere;padding:.65rem .75rem;border-radius:8px;background:var(--soft);color:var(--fg)}"
        "a{display:inline-block;margin-top:1rem;padding:.65rem .9rem;border:1px solid var(--border);border-radius:8px;color:var(--fg);text-decoration:none;font-weight:700}"
        "</style></head><body><main><div class='tag'>Web process recovery</div>"
        "<h1>This tab stopped unexpectedly</h1><p>%s</p><p><code>%s</code></p>"
        "<p>NiOn itself is still running. Reloading creates a fresh WebKit process and keeps the normal Tor-only navigation checks.</p>"
        "<a href='nion://reload-crashed/'>Reload Tab</a></main></body></html>",
        safe_reason, safe_uri);
    g_free(safe_reason);
    g_free(safe_uri);
    return html;
}

void on_webview_title_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    NionTab *tab = user_data;
    const gchar *title = webkit_web_view_get_title(WEBKIT_WEB_VIEW(object));

    gchar *fallback = NULL;
    if (!title || !*title) {
        fallback = nion_tab_fallback_title(tab);
        title = fallback;
    }

    gtk_label_set_text(GTK_LABEL(tab->title_label), title);
    gtk_widget_set_tooltip_text(tab->title_label, title);
    g_free(fallback);

    if (nion_current_tab(tab->app) == tab)
        nion_update_window_title(tab->app, tab);

    /* Many pages report their real title after the load finished, so the entry
     * was stored with the raw URL as a placeholder. Fill it in, but never
     * overwrite a title that was already good. */
    if (title && *title)
        nion_history_upgrade_title(tab->app, webkit_web_view_get_uri(WEBKIT_WEB_VIEW(object)),
                                   title);
}

void on_webview_favicon_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    NionTab *tab = user_data;
    GdkTexture *favicon = webkit_web_view_get_favicon(WEBKIT_WEB_VIEW(object));

    if (favicon) {
        gtk_picture_set_paintable(GTK_PICTURE(tab->favicon_picture), GDK_PAINTABLE(favicon));
        gtk_widget_set_visible(tab->favicon_picture, TRUE);
    } else {
        gtk_picture_set_paintable(GTK_PICTURE(tab->favicon_picture), NULL);
        gtk_widget_set_visible(tab->favicon_picture, FALSE);
    }
}

void on_webview_uri_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)pspec;
    NionTab *tab = user_data;
    NionApp *app = tab->app;

    nion_schedule_session_save(app);
    if (nion_current_tab(app) != tab)
        return;

    if (tab->display_uri_override) {
        nion_set_address_text(app, tab->display_uri_override);
        nion_update_bookmark_button(app);
        return;
    }

    const gchar *uri = webkit_web_view_get_uri(WEBKIT_WEB_VIEW(object));
    if (uri && !tab->home_page && !g_str_equal(uri, "about:blank"))
        nion_set_address_text(app, uri);
    nion_update_bookmark_button(app);
}

void on_back_forward_list_changed(WebKitBackForwardList *list,
                                         WebKitBackForwardListItem *item_added,
                                         GList *items_removed,
                                         gpointer user_data)
{
    (void)list;
    (void)item_added;
    (void)items_removed;
    NionTab *tab = user_data;

    if (nion_current_tab(tab->app) == tab)
        nion_update_controls(tab->app);
    nion_schedule_session_save(tab->app);
}

void on_webview_progress_changed(GObject *object, GParamSpec *pspec, gpointer user_data)
{
    (void)object;
    (void)pspec;
    NionTab *tab = user_data;
    NionApp *app = tab->app;

    if (nion_current_tab(app) != tab || tab->home_page || tab->error_page)
        return;

    nion_update_progress(app, tab);

    if (app->tor_ready && webkit_web_view_is_loading(tab->web_view)) {
        gint percent = (gint)(webkit_web_view_get_estimated_load_progress(tab->web_view) * 100.0 + 0.5);
        gchar *status = g_strdup_printf("● TOR CONNECTED — loading %d%%", percent);
        nion_set_status(app, status);
        g_free(status);
    }
}

static gboolean nion_retry_cancelled_onion(gpointer user_data)
{
    NionTab *tab = user_data;
    NionApp *app = tab->app;
    tab->retry_source_id = 0;

    if (!tab->retry_uri || !app->tor_ready || app->shutting_down)
        goto out;

    if (webkit_web_view_is_loading(tab->web_view))
        goto out;

    gchar *uri = g_strdup(tab->retry_uri);
    g_clear_pointer(&tab->retry_uri, g_free);
    tab->home_page = FALSE;
    tab->error_page = FALSE;
    tab->load_failed = FALSE;
    g_clear_pointer(&tab->display_uri_override, g_free);

    nion_set_status(app, "● TOR CONNECTED — retrying onion…");
    webkit_web_view_load_uri(tab->web_view, uri);
    g_free(uri);
    return G_SOURCE_REMOVE;

out:
    g_clear_pointer(&tab->retry_uri, g_free);
    return G_SOURCE_REMOVE;
}

static gboolean nion_schedule_onion_retry(NionTab *tab, const gchar *uri)
{
    if (!uri || !*uri || tab->onion_cancel_retries >= 1 || tab->retry_source_id)
        return FALSE;

    tab->onion_cancel_retries++;
    g_free(tab->retry_uri);
    tab->retry_uri = g_strdup(uri);
    tab->retry_source_id = g_timeout_add(NION_ONION_RETRY_DELAY_MS,
                                         nion_retry_cancelled_onion,
                                         tab);
    return TRUE;
}

void on_webview_insecure_content_detected(WebKitWebView *web_view,
                                                   WebKitInsecureContentEvent event,
                                                   gpointer user_data)
{
    (void)web_view;
    NionTab *tab = user_data;
    if (!tab)
        return;

    if (event == WEBKIT_INSECURE_CONTENT_RUN)
        tab->mixed_content_run = TRUE;
    else if (event == WEBKIT_INSECURE_CONTENT_DISPLAYED)
        tab->mixed_content_displayed = TRUE;
    else
        tab->mixed_content_other = TRUE;

    if (nion_current_tab(tab->app) == tab) {
        nion_update_site_info(tab->app);
        if (tab->app->tor_ready)
            nion_set_status(tab->app, "● TOR CONNECTED — MIXED CONTENT DETECTED");
    }
}

void on_webview_web_process_terminated(WebKitWebView *web_view,
                                               WebKitWebProcessTerminationReason reason,
                                               gpointer user_data)
{
    NionTab *tab = user_data;
    if (!tab || !tab->app || tab->app->shutting_down)
        return;

    /* Avoid a recovery-page respawn loop if even the fresh process fails. */
    if (tab->web_process_terminated) {
        if (nion_current_tab(tab->app) == tab)
            nion_set_status(tab->app, "● TOR CONNECTED — WEB PROCESS RECOVERY FAILED");
        return;
    }

    const gchar *current_uri = tab->display_uri_override && *tab->display_uri_override
        ? tab->display_uri_override
        : webkit_web_view_get_uri(web_view);
    gchar *validation = NULL;
    gboolean keep_uri = current_uri && *current_uri &&
        !g_str_equal(current_uri, "about:blank") &&
        nion_validate_uri(current_uri, &validation);
    g_free(validation);

    g_clear_pointer(&tab->web_process_uri, g_free);
    if (keep_uri)
        tab->web_process_uri = g_strdup(current_uri);

    nion_clear_retry(tab);
    if (tab->http_warning_decision) {
        webkit_policy_decision_ignore(tab->http_warning_decision);
        g_clear_object(&tab->http_warning_decision);
    }
    nion_close_http_warning(tab);
    g_clear_pointer(&tab->http_warning_uri, g_free);

    tab->web_process_terminated = TRUE;
    tab->home_page = FALSE;
    tab->error_page = TRUE;
    tab->load_failed = TRUE;
    tab->connection_committed = FALSE;
    tab->mixed_content_displayed = FALSE;
    tab->mixed_content_run = FALSE;
    tab->mixed_content_other = FALSE;
    g_clear_pointer(&tab->display_uri_override, g_free);
    if (tab->web_process_uri)
        tab->display_uri_override = g_strdup(tab->web_process_uri);

    gchar *html = nion_web_process_recovery_html(reason, tab->web_process_uri);
    webkit_web_view_set_zoom_level(web_view, 1.0);
    webkit_web_view_load_html(web_view, html, "about:blank");
    g_free(html);

    if (nion_current_tab(tab->app) == tab) {
        const gchar *status = reason == WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT
            ? "● TOR CONNECTED — TAB WEB PROCESS HIT MEMORY LIMIT — RELOAD AVAILABLE"
            : "● TOR CONNECTED — TAB WEB PROCESS TERMINATED — RELOAD AVAILABLE";
        nion_set_status(tab->app, status);
    }
    nion_schedule_session_save(tab->app);
    nion_update_controls(tab->app);
}

/* ---- v2.4.0 #2: scroll position ---- */

/* Records a measured position, together with the address it belongs to. Called
 * only from measurement callbacks, so the pair is never assembled from a guess. */
static void nion_scroll_remember(NionTab *tab, gint y)
{
    if (!tab)
        return;
    const gchar *uri = nion_tab_recorded_uri(tab);
    if (!uri || !*uri)
        return;

    if (g_strcmp0(tab->scroll_uri, uri) != 0) {
        g_free(tab->scroll_uri);
        tab->scroll_uri = g_strdup(uri);
    }
    gint bounded = nion_scroll_clamp(y);
    if (bounded == tab->scroll_y)
        return;
    tab->scroll_y = bounded;
    /* The session file is rewritten on a delay, not per scroll event. */
    nion_schedule_session_save(tab->app);
}

static void nion_scroll_measured(GObject *object, GAsyncResult *result, gpointer user_data)
{
    WebKitWebView *web_view = WEBKIT_WEB_VIEW(object);
    GtkWidget *page = GTK_WIDGET(user_data);
    NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;

    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(web_view, result, &error);
    if (value) {
        gchar *text = jsc_value_to_string(value);
        gint y = nion_scroll_parse_result(text);
        g_free(text);
        if (y >= 0)
            nion_scroll_remember(tab, y);
        g_clear_object(&value);
    }
    g_clear_error(&error);
    if (page)
        g_object_unref(page);
}

static gboolean nion_scroll_probe_timeout(gpointer user_data)
{
    GtkWidget *page = GTK_WIDGET(user_data);
    NionTab *tab = page ? g_object_get_data(G_OBJECT(page), "nion-tab") : NULL;
    if (tab)
        tab->scroll_probe_id = 0;
    if (tab && tab->web_view && !tab->home_page && !tab->error_page) {
        webkit_web_view_evaluate_javascript(tab->web_view,
                                            nion_scroll_probe_script(), -1,
                                            NULL, NULL, NULL,
                                            nion_scroll_measured,
                                            g_object_ref(tab->page));
    }
    if (page)
        g_object_unref(page);
    return G_SOURCE_REMOVE;
}

/* A wheel/touch scroll schedules one measurement. The debounce is the same idea
 * the session save already uses: measure once the user has stopped, not on every
 * event.
 *
 * The signal returns gboolean, and FALSE is the whole point: TRUE means the
 * controller claimed the event and WebKit never sees it. This handler has no
 * reason to claim a wheel event (2.4.0 declared it void, so the undefined
 * register value was read as TRUE and the page stopped scrolling). */
gboolean on_webview_scroll(GtkEventControllerScroll *controller, gdouble dx, gdouble dy,
                           gpointer user_data)
{
    (void)controller;
    (void)dx;
    NionTab *tab = user_data;
    if (!tab || !tab->web_view || tab->home_page || tab->error_page)
        return FALSE;
    if (dy == 0.0)
        return FALSE; /* horizontal or no movement: not a position change */

    if (tab->scroll_probe_id)
        g_source_remove(tab->scroll_probe_id);
    tab->scroll_probe_id = g_timeout_add(NION_SCROLL_SAVE_DELAY_MS,
                                         nion_scroll_probe_timeout,
                                         g_object_ref(tab->page));
    return FALSE;
}

/* v2.4.1: the address of the link under the pointer. WebKit reports the mouse
 * target itself (no injected listener), and a link target carries the URI a
 * click would open. Only the current tab may write the bottom line: a
 * background tab also receives the signal while the pointer moves, and it must
 * not overwrite the visible tab's hint. */
void on_webview_mouse_target_changed(WebKitWebView *web_view,
                                     WebKitHitTestResult *hit_test_result,
                                     guint modifiers, gpointer user_data)
{
    (void)web_view;
    (void)modifiers;
    NionTab *tab = user_data;
    if (!tab || !tab->app)
        return;
    if (tab != nion_current_tab(tab->app))
        return;

    const gchar *uri = NULL;
    if (hit_test_result && webkit_hit_test_result_context_is_link(hit_test_result))
        uri = webkit_hit_test_result_get_link_uri(hit_test_result);
    nion_link_preview(tab->app, uri);
}

/* Applies a position saved with the session, once, and only if the page that
 * finished loading is the address the position was measured on. */
static void nion_scroll_restore_if_pending(NionTab *tab)
{
    if (!tab || !tab->web_view || tab->restore_scroll_y <= 0)
        return;

    gint y = 0;
    const gchar *current = webkit_web_view_get_uri(tab->web_view);
    gboolean applicable = nion_scroll_should_restore(tab->restore_scroll_uri, current,
                                                     tab->restore_scroll_y, &y);

    /* Dropped either way: a pending position must not survive to a later load and
     * land on a page it was never measured on. */
    g_clear_pointer(&tab->restore_scroll_uri, g_free);
    tab->restore_scroll_y = 0;
    if (!applicable)
        return;

    gchar *script = nion_scroll_restore_script(y);
    if (!script)
        return;
    webkit_web_view_evaluate_javascript(tab->web_view, script, -1, NULL, NULL, NULL,
                                        nion_scroll_measured,
                                        g_object_ref(tab->page));
    g_free(script);
}

void on_webview_load_changed(WebKitWebView *web_view, WebKitLoadEvent event, gpointer user_data)
{
    NionTab *tab = user_data;
    NionApp *app = tab->app;

    const gchar *dbg_uri = webkit_web_view_get_uri(tab->web_view);
    nion_load_debug_log("[DBG] t=%.3f load-changed event=%d uri=%s\n",
                        (double)g_get_monotonic_time() / 1000000.0,
                        (int)event, dbg_uri ? dbg_uri : "(null)");

    switch (event) {
    case WEBKIT_LOAD_STARTED: {
        /* v2.4.1: a hover hint describes the page that was on screen. Once a
         * navigation starts, it no longer describes what is loading. */
        if (tab == nion_current_tab(app))
            nion_link_preview(app, NULL);
        /* v2.3.14: a new navigation starts a new report. The page host is NOT
         * taken here: at this point the view can still report the previous
         * address, which is the mistake that made the first attempt classify
         * every request as third-party. The host is set at COMMITTED below. */
        if (tab->resources)
            nion_page_resources_reset(tab->resources, NULL);
        nion_set_onion_location(tab, NULL);
        tab->connection_committed = FALSE;
        tab->mixed_content_displayed = FALSE;
        tab->mixed_content_run = FALSE;
        tab->mixed_content_other = FALSE;
        tab->https_upgrade_refused = FALSE;
        /* If the user navigated somewhere that is neither the pending http
         * origin nor its https twin, the strict-HTTPS upgrade is over. */
        const gchar *started_uri = webkit_web_view_get_uri(web_view);
        if (tab->https_upgrade_from && started_uri &&
            g_strcmp0(started_uri, tab->https_upgrade_from) != 0) {
            gchar *twin = nion_https_upgrade_uri(tab->https_upgrade_from);
            gboolean is_twin = twin && g_strcmp0(started_uri, twin) == 0;
            g_free(twin);
            if (!is_twin)
                g_clear_pointer(&tab->https_upgrade_from, g_free);
        }
        if (!tab->home_page && !tab->error_page) {
            tab->load_failed = FALSE;
            if (nion_current_tab(app) == tab)
                nion_set_status(app, "● TOR CONNECTED — loading 0%");
        }
        break;
    }
    case WEBKIT_LOAD_REDIRECTED:
        break;
    case WEBKIT_LOAD_COMMITTED: {
        tab->onion_cancel_retries = 0;
        tab->connection_committed = TRUE;
        nion_tab_touch(tab);
        /* A successful commit (https twin or anything else) ends any pending
         * strict-HTTPS upgrade attempt. */
        g_clear_pointer(&tab->https_upgrade_from, g_free);
        const gchar *committed_uri = webkit_web_view_get_uri(web_view);
        if (!nion_uri_is_http_clearnet(committed_uri))
            g_clear_pointer(&tab->http_allowed_origin, g_free);
        nion_apply_site_zoom(tab, committed_uri);
        nion_apply_site_javascript(tab, committed_uri);
        /* v2.3.14: only here is the page's own host trustworthy. Setting it does
         * not discard what was already counted, it reclassifies it. */
        if (tab->resources)
            nion_page_resources_set_page_uri(tab->resources, committed_uri);
        nion_schedule_session_save(app);
        break;
    }
    case WEBKIT_LOAD_FINISHED:
        nion_schedule_session_save(app);
        /* Measured, not assumed: the window test reads this line, because a
         * label in a panel that is not open cannot be observed from outside. */
        if (g_getenv("NION_TAB_DEBUG") && tab->resources) {
            gchar *report = nion_page_resources_summary(tab->resources);
            g_printerr("page-resources uri=%s summary=%s\n",
                       webkit_web_view_get_uri(web_view) ? webkit_web_view_get_uri(web_view) : "(null)",
                       report ? report : "(null)");
            g_free(report);
        }
        if (!tab->load_failed && !tab->error_page && !tab->home_page)
            nion_detect_onion_location(tab);
        /* Local history. Record at FINISHED, not STARTED, and only for a load
         * that actually produced a page: a failed load, an error page or the
         * internal home page is not something the user visited. The module
         * itself refuses Private Windows and any non-http(s) URI. */
        if (!tab->load_failed && !tab->error_page && !tab->home_page)
            nion_history_record(app, webkit_web_view_get_uri(web_view),
                                webkit_web_view_get_title(web_view));
        /* v2.4.0 #2: restore where the user was. The address check happens in
         * nion_scroll_should_restore(), so a redirect or an error page opens at
         * the top instead of at an offset measured on another page. */
        if (!tab->load_failed && !tab->error_page && !tab->home_page)
            nion_scroll_restore_if_pending(tab);
        if (nion_current_tab(app) == tab) {
            gtk_widget_set_visible(app->progress_bar, FALSE);
            if (app->tor_ready && !tab->load_failed && !tab->error_page)
                nion_set_status(app, nion_tab_has_mixed_content(tab)
                    ? "● TOR CONNECTED — MIXED CONTENT DETECTED"
                    : "● TOR CONNECTED");
        }
        break;
    }

    (void)web_view;
    nion_update_controls(app);
}

gboolean on_webview_load_failed(WebKitWebView *web_view,
                                       WebKitLoadEvent load_event,
                                       const gchar *failing_uri,
                                       GError *error,
                                       gpointer user_data)
{
    (void)web_view;
    NionTab *tab = user_data;
    NionApp *app = tab->app;

    nion_load_debug_log("[DBG] t=%.3f load-failed event=%d uri=%s domain=%s code=%d message=%s\n",
                        (double)g_get_monotonic_time() / 1000000.0,
                        (int)load_event, failing_uri ? failing_uri : "(null)",
                        error ? g_quark_to_string(error->domain) : "(null)",
                        error ? error->code : -1,
                        error && error->message ? error->message : "(null)");

    /* A second failure callback for the same https upgrade (TLS then
     * load-failed) must not stack a second refusal over the first. */
    if (tab->https_upgrade_refused && failing_uri &&
        nion_uri_is_https_clearnet(failing_uri)) {
        tab->https_upgrade_refused = FALSE;
        return TRUE;
    }

    /* A frame WebKit abandoned because of a policy change is not a page
     * failure. This is the error the strict-HTTPS upgrade below provokes: it
     * ignores the http:// decision and starts the https:// twin, and WebKitGTK
     * 2.52 then reports the dropped frame as
     * WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE. Building an
     * error page here replaced a perfectly healthy page (the https load that
     * was already in flight) and only a manual reload recovered it.
     *
     * The interruption still keeps the provisional-onion retry alive, because
     * a cancelled onion navigation before commit is worth one more attempt. */
    if (nion_load_error_is_navigation_interruption(error)) {
        if (load_event == WEBKIT_LOAD_STARTED && app->tor_ready &&
            nion_uri_is_onion(failing_uri) && nion_schedule_onion_retry(tab, failing_uri)) {
            /* load-failed is followed by LOAD_FINISHED. Mark this load as
             * failed so LOAD_FINISHED does not overwrite the retry status. */
            tab->load_failed = TRUE;
            if (nion_current_tab(app) == tab)
                nion_set_status(app, "● TOR CONNECTED — onion navigation interrupted, retrying…");
            return TRUE;
        }

        /* The retry this tab was allowed is used up and the load still did not
         * arrive. That is not a verdict about the service: the same session can
         * fetch the page on a second run (measured 2026-12-02: 1 of 3 cold
         * attempts was cancelled, the other two loaded). Wording matters here:
         * "Onion service unavailable" for a service that answers in 7 s is a
         * false statement, so this page says only what was observed. */
        if (app->tor_ready && !tab->retry_source_id &&
            tab->onion_cancel_retries >= 1 && nion_uri_is_onion(failing_uri)) {
            tab->load_failed = TRUE;
            nion_show_error_page(tab,
                                 "Onion error",
                                 "Onion page did not finish loading",
                                 "Tor is connected. NiOn asked for this address twice and the "
                                 "page did not arrive. Reload to try again.",
                                 failing_uri,
                                 TRUE);
            if (nion_current_tab(app) == tab)
                nion_set_status(app, "● TOR CONNECTED — ONION PAGE DID NOT LOAD");
        }
        return TRUE;
    }

    /* Strict HTTPS (v2.1 #5): if an auto-upgraded https:// load fails, the site
     * has no working HTTPS. Refuse the silent downgrade. With HTTPS-only on,
     * the plain HTTP address is refused. With it off, the explicit warning
     * lets the user continue over clearnet HTTP for this origin. Do not run
     * this for http:// failing URIs (those come from the warning's Continue
     * path, not from an upgrade).
     *
     * Cancellations never reach this point: they are classified as navigation
     * interruptions at the top of this function and return early. */
    if (tab->https_upgrade_from && failing_uri &&
        nion_uri_is_https_clearnet(failing_uri)) {
        gchar *original = g_steal_pointer(&tab->https_upgrade_from);
        g_clear_pointer(&tab->http_warning_uri, g_free);
        g_clear_object(&tab->http_warning_decision);
        tab->https_upgrade_refused = TRUE;
        if (nion_https_only_blocks_http(app->https_only, original)) {
            tab->load_failed = TRUE;
            nion_show_error_page(tab,
                                 "HTTPS required",
                                 "Plain HTTP was refused",
                                 "HTTPS-only is on. NiOn did not open this clearnet address over plain HTTP. .onion addresses stay on HTTP.",
                                 original,
                                 TRUE);
            nion_set_status(app, app->tor_ready
                ? "● TOR CONNECTED — HTTPS REQUIRED"
                : "○ TOR NOT READY — HTTPS REQUIRED");
        } else {
            nion_show_http_warning(tab, original);
        }
        g_free(original);
        nion_update_controls(app);
        return TRUE;
    }

    /* Cancellation and policy interruptions are classified together at the top
     * of this function (nion_load_error_is_navigation_interruption). Neither is
     * a page failure, so no error page may be built from them. */

    tab->load_failed = TRUE;

    if (!app->tor_ready || app->tor_failed) {
        nion_show_error_page(tab,
                             "Tor error",
                             "Tor is not available",
                             app->tor_last_log ? app->tor_last_log : "NiOn cannot reach the Tor SOCKS proxy.",
                             failing_uri,
                             TRUE);
        nion_set_status(app, "○ TOR ERROR — browsing blocked");
        return TRUE;
    }

    if (g_error_matches(error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_UNKNOWN_PROTOCOL)) {
        nion_show_error_page(tab,
                             "Address error",
                             "Unsupported protocol",
                             "NiOn only opens HTTP and HTTPS websites.",
                             failing_uri,
                             TRUE);
        nion_set_status(app, "● TOR CONNECTED — ADDRESS ERROR");
        return TRUE;
    }

    if (nion_uri_is_onion(failing_uri)) {
        gchar *detail = g_strdup_printf(
            "Tor is connected, but the onion service could not be loaded. %s",
            error && error->message ? error->message : "The service may be offline or temporarily unreachable.");
        nion_show_error_page(tab,
                             "Onion error",
                             "Onion service unavailable",
                             detail,
                             failing_uri,
                             TRUE);
        g_free(detail);
        nion_set_status(app, "● TOR CONNECTED — ONION ERROR");
        return TRUE;
    }

    gchar *detail = g_strdup_printf(
        "Tor is connected, but the website could not be loaded. %s",
        error && error->message ? error->message : "The website may be unavailable.");
    nion_show_error_page(tab,
                         "Website error",
                         "Website unavailable through Tor",
                         detail,
                         failing_uri,
                         TRUE);
    g_free(detail);
    nion_set_status(app, "● TOR CONNECTED — WEBSITE ERROR");
    return TRUE;
}

gboolean on_webview_tls_failed(WebKitWebView *web_view,
                                      const gchar *failing_uri,
                                      GTlsCertificate *certificate,
                                      GTlsCertificateFlags errors,
                                      gpointer user_data)
{
    (void)web_view;
    (void)certificate;
    (void)errors;

    NionTab *tab = user_data;
    NionApp *app = tab->app;
    tab->load_failed = TRUE;

    /* A second failure callback for the same https upgrade must not stack. */
    if (tab->https_upgrade_refused && failing_uri &&
        nion_uri_is_https_clearnet(failing_uri)) {
        tab->https_upgrade_refused = FALSE;
        return TRUE;
    }

    /* Strict HTTPS (v2.1 #5): an auto-upgraded https:// twin whose TLS
     * certificate is invalid must not silently downgrade either. Treat it
     * like the upgrade-failure path. HTTPS-only refuses the plain HTTP
     * fallback; with HTTPS-only off the warning lets the user decide. */
    if (tab->https_upgrade_from && failing_uri &&
        nion_uri_is_https_clearnet(failing_uri)) {
        gchar *original = g_steal_pointer(&tab->https_upgrade_from);
        g_clear_pointer(&tab->http_warning_uri, g_free);
        g_clear_object(&tab->http_warning_decision);
        tab->https_upgrade_refused = TRUE;
        if (nion_https_only_blocks_http(app->https_only, original)) {
            nion_show_error_page(tab,
                                 "HTTPS required",
                                 "Plain HTTP was refused",
                                 "HTTPS-only is on. NiOn did not open this clearnet address over plain HTTP. .onion addresses stay on HTTP.",
                                 original,
                                 TRUE);
            nion_set_status(app, "● TOR CONNECTED — HTTPS REQUIRED");
        } else {
            nion_show_http_warning(tab, original);
        }
        g_free(original);
        nion_update_controls(app);
        return TRUE;
    }

    nion_show_error_page(tab,
                         "TLS error",
                         "Secure connection could not be verified",
                         "NiOn refused the site's TLS certificate. The certificate is invalid, expired, untrusted, or does not match the website.",
                         failing_uri,
                         TRUE);
    nion_set_status(app, "● TOR CONNECTED — TLS ERROR");
    return TRUE;
}

gboolean on_webview_decide_policy(WebKitWebView *web_view,
                                         WebKitPolicyDecision *decision,
                                         WebKitPolicyDecisionType decision_type,
                                         gpointer user_data)
{
    (void)web_view;
    NionTab *tab = user_data;
    NionApp *app = tab->app;

    if (decision_type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        WebKitResponsePolicyDecision *response_decision = WEBKIT_RESPONSE_POLICY_DECISION(decision);

        if (!webkit_response_policy_decision_is_mime_type_supported(response_decision)) {
            if (!app->tor_ready) {
                webkit_policy_decision_ignore(decision);
                nion_set_status(app, "○ TOR OFFLINE — DOWNLOAD BLOCKED");
                return TRUE;
            }

            webkit_policy_decision_download(decision);
            return TRUE;
        }

        return FALSE;
    }

    if (decision_type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
        decision_type != WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION)
        return FALSE;

    WebKitNavigationAction *action = webkit_navigation_policy_decision_get_navigation_action(
        WEBKIT_NAVIGATION_POLICY_DECISION(decision));
    WebKitURIRequest *request = action ? webkit_navigation_action_get_request(action) : NULL;
    const gchar *uri = request ? webkit_uri_request_get_uri(request) : NULL;
    gboolean user_gesture = action && webkit_navigation_action_is_user_gesture(action);

    /* Defense in depth on top of javascript-can-open-windows-automatically=FALSE:
     * a new browsing context is accepted only when WebKit attributes it to a
     * direct user gesture. target=_blank links clicked by the user still open
     * as NiOn tabs; script-driven popup/window attempts are discarded. */
    if (decision_type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION && !user_gesture) {
        webkit_policy_decision_ignore(decision);
        nion_set_status(app, app->tor_ready
            ? "● TOR CONNECTED — POPUP BLOCKED (NO USER GESTURE)"
            : "○ TOR OFFLINE — POPUP BLOCKED");
        return TRUE;
    }

    /* External protocol escape guard. HTTP/HTTPS remain inside NiOn. file:,
     * javascript:, data:, blob:, about: and nion: are never handed to the OS.
     * Other schemes may leave NiOn only after a direct user gesture and an
     * explicit warning that Tor-only guarantees end at the application edge. */
    gchar *external_scheme = nion_external_protocol_scheme(uri);
    if (external_scheme) {
        webkit_policy_decision_ignore(decision);
        if (user_gesture) {
            nion_show_external_protocol_prompt(tab, uri, external_scheme);
            nion_set_status(app, app->tor_ready
                ? "● TOR CONNECTED — EXTERNAL APPLICATION CONFIRMATION REQUIRED"
                : "○ TOR OFFLINE — EXTERNAL APPLICATION CONFIRMATION REQUIRED");
        } else {
            nion_set_status(app, app->tor_ready
                ? "● TOR CONNECTED — EXTERNAL PROTOCOL BLOCKED (NO USER GESTURE)"
                : "○ TOR OFFLINE — EXTERNAL PROTOCOL BLOCKED");
        }
        g_free(external_scheme);
        return TRUE;
    }

    /* Internal recovery action from the local WebProcess crash page. Never
     * send the nion:// URI to the network or URI validator. */
    if (uri && g_str_has_prefix(uri, "nion://reload-crashed")) {
        webkit_policy_decision_ignore(decision);
        nion_reload_crashed_tab(tab);
        return TRUE;
    }

    /* Internal action from the Start Page ("New Identity" button). Only a
     * direct user click may rotate the circuit; an auto-navigation from any
     * page (remote or local) without a gesture is ignored so a site cannot
     * force repeated rotations. */
    if (uri && g_str_has_prefix(uri, "nion://new-identity")) {
        webkit_policy_decision_ignore(decision);
        if (user_gesture)
            nion_request_new_identity(tab->app);
        return TRUE;
    }

    /* v2.3.2 (T1-4): "Try Tor again" on the start page and the Tor error page.
     * Requires a user gesture for the same reason as New Identity: starting a
     * daemon is an action, and a page must not be able to trigger it. */
    if (uri && g_str_has_prefix(uri, "nion://retry-tor")) {
        webkit_policy_decision_ignore(decision);
        if (user_gesture) {
            if (nion_retry_tor(tab->app)) {
                /* The error page on screen describes a state that no longer
                 * holds, so replace it with the start page: that is where the
                 * fresh bootstrap percentage is shown. */
                nion_load_home(tab);
            }
        }
        return TRUE;
    }

    if (!uri || g_str_equal(uri, "about:blank"))
        return FALSE;

    if (!app->tor_ready) {
        webkit_policy_decision_ignore(decision);
        nion_show_error_page(tab,
                             "Tor error",
                             "Tor is not available",
                             app->tor_last_log ? app->tor_last_log
                                               : "NiOn blocks web navigation until Tor is connected.",
                             uri,
                             TRUE);
        nion_set_status(app, "○ TOR OFFLINE — navigation blocked");
        nion_update_controls(app);
        return TRUE;
    }

    /* A real navigation after a provisional onion cancellation supersedes
     * the pending retry. This prevents a stale timer from pulling the tab
     * back to the old onion URL. */
    if (tab->retry_source_id && g_strcmp0(uri, tab->retry_uri) != 0)
        nion_clear_retry(tab);

    gchar *validation = NULL;
    if (!nion_validate_uri(uri, &validation)) {
        webkit_policy_decision_ignore(decision);
        nion_show_error_page(tab,
                             "Address error",
                             nion_uri_is_onion(uri) ? "Invalid .onion address" : "Unsupported address",
                             validation ? validation : "NiOn cannot open this address.",
                             uri,
                             FALSE);
        nion_set_status(app, "● TOR CONNECTED — ADDRESS ERROR");
        g_free(validation);
        nion_update_controls(app);
        return TRUE;
    }

    if (decision_type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION) {
        nion_apply_content_blocking(tab, uri);
        nion_apply_site_javascript(tab, uri);
        /* v2.3.7 (T2-10): a filter only affects requests made after it is
         * applied, so the choice has to be re-applied on every navigation. */
        nion_data_saver_apply(tab);
    }

    if (decision_type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION &&
        nion_uri_is_http_clearnet(uri)) {
        gchar *origin = nion_http_origin_key(uri);
        gboolean already_allowed = origin && tab->http_allowed_origin &&
            g_strcmp0(origin, tab->http_allowed_origin) == 0;
        g_free(origin);
        /* A previous Continue must not keep plain HTTP open after HTTPS-only
         * is turned back on. */
        if (nion_https_only_blocks_http(app->https_only, uri))
            already_allowed = FALSE;

        if (!already_allowed) {
            /* Strict HTTPS (v2.1 #5): try the https:// twin first instead of
             * loading plaintext clearnet HTTP. Only when the site genuinely
             * has no HTTPS (the upgraded load fails below) does NiOn either
             * refuse the address (HTTPS-only on) or show the explicit
             * plain-HTTP warning (HTTPS-only off). */
            gchar *https_twin = nion_https_upgrade_uri(uri);
            if (https_twin && g_strcmp0(https_twin, uri) != 0 &&
                !tab->https_upgrade_from) {
                webkit_policy_decision_ignore(decision);
                tab->https_upgrade_from = g_strdup(uri);
                webkit_web_view_load_uri(tab->web_view, https_twin);
                nion_set_status(app, "● TOR CONNECTED — UPGRADING TO HTTPS");
                g_free(https_twin);
                nion_update_controls(app);
                return TRUE;
            }
            g_free(https_twin);

            if (tab->http_warning_decision) {
                webkit_policy_decision_ignore(decision);
                nion_update_controls(app);
                return TRUE;
            }

            if (nion_https_only_blocks_http(app->https_only, uri)) {
                webkit_policy_decision_ignore(decision);
                tab->load_failed = TRUE;
                nion_show_error_page(tab,
                                     "HTTPS required",
                                     "Plain HTTP was refused",
                                     "HTTPS-only is on. NiOn did not open this clearnet address over plain HTTP. .onion addresses stay on HTTP.",
                                     uri,
                                     TRUE);
                nion_set_status(app, app->tor_ready
                    ? "● TOR CONNECTED — HTTPS REQUIRED"
                    : "○ TOR NOT READY — HTTPS REQUIRED");
                nion_update_controls(app);
                return TRUE;
            }

            tab->http_warning_decision = g_object_ref(decision);
            nion_show_http_warning(tab, uri);
            nion_update_controls(app);
            return TRUE;
        }
    }

    if (tab->error_page) {
        tab->error_page = FALSE;
        tab->load_failed = FALSE;
        g_clear_pointer(&tab->display_uri_override, g_free);
    }

    nion_policy_decision_use_for_uri(tab, decision, uri);
    return TRUE;
}

static void nion_context_menu_relabel_stock(WebKitContextMenu *context_menu,
                                             WebKitContextMenuAction stock_action,
                                             const gchar *label)
{
    /* webkit_context_menu_get_items() returns WebKit-owned storage. Never free
     * or mutate that GList directly. Iterate through the indexed API instead,
     * then replace the matching stock item at the same position. */
    guint n_items = webkit_context_menu_get_n_items(context_menu);

    for (guint position = 0; position < n_items; position++) {
        WebKitContextMenuItem *item =
            webkit_context_menu_get_item_at_position(context_menu, position);
        if (!item || webkit_context_menu_item_get_stock_action(item) != stock_action)
            continue;

        WebKitContextMenuItem *replacement =
            webkit_context_menu_item_new_from_stock_action_with_label(stock_action, label);

        /* ContextMenuItem derives from GInitiallyUnowned. Sink our reference
         * before handing it to WebKit so the ownership is unambiguous across
         * WebKitGTK versions, then release only our own reference. */
        g_object_ref_sink(replacement);
        webkit_context_menu_remove(context_menu, item);
        webkit_context_menu_insert(context_menu, replacement, (gint)position);
        g_object_unref(replacement);
        break;
    }
}

gboolean on_webview_context_menu(WebKitWebView *web_view,
                                        WebKitContextMenu *context_menu,
                                        WebKitHitTestResult *hit_test_result,
                                        gpointer user_data)
{
    (void)web_view;
    (void)hit_test_result;
    NionTab *tab = user_data;

    /* Keep WebKit's context-sensitive actions (editing, media controls,
     * link/image downloads, spelling, etc.) and only adapt browser-facing
     * wording to NiOn's tab model. The stock "new window" actions route
     * through WebView::create, which NiOn already maps to a new tab. */
    nion_context_menu_relabel_stock(context_menu,
        WEBKIT_CONTEXT_MENU_ACTION_OPEN_LINK_IN_NEW_WINDOW,
        "Open Link in New Tab");
    nion_context_menu_relabel_stock(context_menu,
        WEBKIT_CONTEXT_MENU_ACTION_OPEN_IMAGE_IN_NEW_WINDOW,
        "Open Image in New Tab");
    nion_context_menu_relabel_stock(context_menu,
        WEBKIT_CONTEXT_MENU_ACTION_DOWNLOAD_IMAGE_TO_DISK,
        "Save Image");

    WebKitContextMenuItem *separator = webkit_context_menu_item_new_separator();
    g_object_ref_sink(separator);
    webkit_context_menu_append(context_menu, separator);
    g_object_unref(separator);

    GAction *print_action = g_action_map_lookup_action(
        G_ACTION_MAP(tab->app->window), "print");
    if (print_action) {
        WebKitContextMenuItem *print_item = webkit_context_menu_item_new_from_gaction(
            print_action, "Print / Save as PDF…", NULL);
        g_object_ref_sink(print_item);
        webkit_context_menu_append(context_menu, print_item);
        g_object_unref(print_item);
    }

    return FALSE;
}

WebKitWebView *on_webview_create(WebKitWebView *web_view,
                                        WebKitNavigationAction *navigation_action,
                                        gpointer user_data)
{
    NionApp *app = user_data;

    /* ::decide-policy is the primary popup gate. Repeat the direct-user-gesture
     * requirement here so a future policy-path regression cannot silently
     * recreate script-driven windows. */
    if (!navigation_action || !webkit_navigation_action_is_user_gesture(navigation_action)) {
        if (app)
            nion_set_status(app, app->tor_ready
                ? "● TOR CONNECTED — POPUP BLOCKED (NO USER GESTURE)"
                : "○ TOR OFFLINE — POPUP BLOCKED");
        return NULL;
    }

    /* WebKit requires the WebView returned from ::create to be related to
     * the opener. This is the path used by target=_blank/window.open() and
     * by WebKit's stock "Open ... in New Window" actions that NiOn maps to
     * tabs. Creating an unrelated WebView here can violate WebKit's popup
     * lifecycle/process assumptions and crash the application.
     *
     * Empty string keeps the related view unloaded until WebKit supplies the
     * requested target navigation; do not load NiOn's home page first. */
    NionTab *tab = nion_new_tab_internal(app, "", TRUE, web_view);
    if (tab) {
        tab->home_page = FALSE;
        tab->error_page = FALSE;
    }
    return tab ? tab->web_view : NULL;
}
