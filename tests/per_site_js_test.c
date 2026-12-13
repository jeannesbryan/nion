/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #3 — Safer must not run JavaScript on unencrypted origins.
 *
 * This harness links the real src/per-site.c, so it exercises the policy the
 * browser actually applies rather than a copy of it. It builds a NionApp by hand
 * (no window, no WebKit view) because the decision is pure: security level +
 * URI + the two per-site tables.
 *
 * Deliberately NOT tested: "HTTP://" as an evasion. GLib's g_uri_parse
 * normalises the scheme to lower case (measured: `HTTP://EXAMPLE.COM/` parses
 * with scheme `http`), so a case-sensitive comparison inside the gate would be
 * unobservable from the outside. A mutation that only flips the comparison would
 * survive, and pretending otherwise would be a test that lies. The input is
 * still in the table, so a future refactor that stops parsing the URI and starts
 * string-matching it will be caught by the expectation.
 */

#include "per-site.h"
#include "types.h"

#include <glib.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failed = 0;

static void expect_js(const char *label, NionApp *app, const char *uri, gboolean want)
{
    checks++;
    gboolean got = nion_site_javascript_enabled_for_uri(app, uri);
    if (got != want) {
        failed++;
        fprintf(stderr,
                "MELESET %s: uri=%s level=%d want=%s got=%s\n",
                label, uri, (int)app->security_level,
                want ? "enabled" : "blocked", got ? "enabled" : "blocked");
    }
}

static void expect_gate(const char *label, NionApp *app, const char *uri, gboolean want)
{
    checks++;
    gboolean got = nion_safer_blocks_javascript_for_uri(app, uri);
    if (got != want) {
        failed++;
        fprintf(stderr, "MELESET %s: gate uri=%s level=%d want=%d got=%d\n",
                label, uri, (int)app->security_level, want, got);
    }
}

static void set_rule(NionApp *app, const char *uri, int rule)
{
    /* rule: 0 = none, 1 = allow, 2 = deny */
    if (app->site_javascript_enabled)
        g_hash_table_remove_all(app->site_javascript_enabled);
    if (app->site_javascript_disabled)
        g_hash_table_remove_all(app->site_javascript_disabled);
    if (rule == 0)
        return;

    gchar *key = nion_site_zoom_key_for_uri(uri);
    if (!key)
        return; /* no site key (about:, data:, unparsable): a rule cannot exist */
    if (rule == 1)
        g_hash_table_add(app->site_javascript_enabled, key);
    else
        g_hash_table_add(app->site_javascript_disabled, key);
}

/* Per-URI expectation for a level with no per-site rule. */
static gboolean default_js(NionSecurityLevel level, const char *uri)
{
    if (level != NION_SECURITY_SAFEST)
        return TRUE;
    return FALSE;
}

/* ...and with an explicit allow / deny rule. */
static gboolean ruled_js(NionSecurityLevel level, const char *uri, int rule)
{
    if (rule == 2)
        return FALSE; /* deny wins wherever a rule can exist */
    if (level == NION_SECURITY_SAFEST)
        return TRUE; /* Safest explicit exception */
    return TRUE;
}

int main(void)
{
    const NionSecurityLevel levels[] = {NION_SECURITY_STANDARD, NION_SECURITY_SAFER,
                                        NION_SECURITY_SAFEST};
    const char *level_name[] = {"standard", "safer", "safest"};
    const char *uris[] = {
        "https://example.com/",
        "http://example.com/",
        "HTTP://EXAMPLE.COM/",
        "http://abcdefghijklmnop.onion/",
        "https://abcdefghijklmnop.onion/",
        "about:blank",
        "data:text/html,<p>x</p>",
        "file:///etc/hostname",
        "nion:home",
        "%%%not a uri%%%",
        NULL,
    };

    /* URIs where Safer must block JavaScript, and why. */
    const char *plain_http[] = {
        "http://example.com/",
        "HTTP://EXAMPLE.COM/",
        "http://abcdefghijklmnop.onion/", /* onion over http is still unencrypted */
        "%%%not a uri%%%",                /* unparsable is not proof of encryption */
        NULL,
    };

    static NionApp app;
    memset(&app, 0, sizeof app);
    app.site_javascript_enabled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    app.site_javascript_disabled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    for (int li = 0; li < 3; li++) {
        NionSecurityLevel level = levels[li];
        app.security_level = level;

        /* ---- the gate itself ---- */
        for (int ui = 0; uris[ui]; ui++) {
            gboolean want = FALSE;
            if (level == NION_SECURITY_SAFER) {
                for (int pi = 0; plain_http[pi]; pi++)
                    if (strcmp(uris[ui], plain_http[pi]) == 0)
                        want = TRUE;
            }
            set_rule(&app, uris[ui], 0);
            expect_gate(level_name[li], &app, uris[ui], want);
        }

        /* ---- the policy every caller reads ---- */
        for (int ui = 0; uris[ui]; ui++) {
            const char *uri = uris[ui];
            gboolean blocked_by_safer = FALSE;
            for (int pi = 0; plain_http[pi]; pi++)
                if (strcmp(uri, plain_http[pi]) == 0)
                    blocked_by_safer = (level == NION_SECURITY_SAFER);

            for (int rule = 0; rule <= 2; rule++) {
                set_rule(&app, uri, rule);
                gchar *probe = nion_site_zoom_key_for_uri(uri);
                gboolean has_key = probe != NULL;
                g_free(probe);
                gboolean want;
                if (blocked_by_safer) {
                    /* The point of #3: a rule cannot buy JavaScript back. */
                    want = FALSE;
                } else if (rule == 0 || !has_key) {
                    want = default_js(level, uri);
                } else {
                    want = ruled_js(level, uri, rule);
                }
                expect_js(level_name[li], &app, uri, want);
            }
        }
    }

    /* ---- degenerate inputs keep their documented meaning ---- */
    app.security_level = NION_SECURITY_SAFER;
    set_rule(&app, "http://example.com/", 1);
    expect_js("safer null-app", NULL, "http://example.com/", TRUE);
    expect_js("safer null-uri", &app, NULL, TRUE);
    expect_js("safer empty-uri", &app, "", TRUE);
    expect_gate("gate null-app", NULL, "http://example.com/", FALSE);

    g_hash_table_unref(app.site_javascript_enabled);
    g_hash_table_unref(app.site_javascript_disabled);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
