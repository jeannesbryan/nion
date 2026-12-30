/* Copyright (C) 2026 Jeannes Bryan */

/* Local-network URI gate and HTTPS upgrade, compiled from src/navigation.c. */

#include "navigation.h"

#include <glib.h>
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

static void blocked(const char *uri)
{
    gchar *message = NULL;
    gboolean allowed = nion_validate_uri(uri, &message);
    checks++;
    if (allowed) {
        failed++;
        fprintf(stderr, "MELESET should block %s\n", uri);
    }
    g_free(message);
}

static void allowed(const char *uri)
{
    gchar *message = NULL;
    gboolean ok_uri = nion_validate_uri(uri, &message);
    checks++;
    if (!ok_uri) {
        failed++;
        fprintf(stderr, "MELESET should allow %s (%s)\n",
                uri, message ? message : "no message");
    }
    g_free(message);
}

int main(void)
{
    blocked("http://localhost/");
    blocked("http://localhost./");
    blocked("http://127.0.0.1/");
    blocked("http://127.0.0.1./");
    blocked("http://127.1/");
    blocked("http://2130706433/");
    blocked("http://0x7f000001/");
    blocked("http://0177.0.0.1/");
    blocked("http://example.local./");
    blocked("http://foo.localhost./");
    blocked("http://[::1]/");
    blocked("http://10.0.0.1/");
    blocked("http://192.168.1.1/");
    blocked("http://169.254.1.1/");
    blocked("https://home.arpa/");

    allowed("https://example.com/");
    allowed("http://example.com/path");
    allowed("https://8.8.8.8/");
    allowed("http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/");

    gchar *up = nion_https_upgrade_uri("http://[2001:db8::1]/x");
    ok("IPv6 upgrade keeps brackets",
       up && strcmp(up, "https://[2001:db8::1]/x") == 0);
    g_free(up);

    up = nion_https_upgrade_uri("http://user:pass@example.com/a");
    ok("upgrade keeps userinfo",
       up && strcmp(up, "https://user:pass@example.com/a") == 0);
    g_free(up);

    up = nion_https_upgrade_uri("http://example.com:8080/a?q=1#f");
    ok("upgrade keeps port, query and fragment",
       up && strcmp(up, "https://example.com:8080/a?q=1#f") == 0);
    g_free(up);

    ok("HTTPS-only blocks clearnet HTTP",
       nion_https_only_blocks_http(TRUE, "http://example.com/path"));
    ok("HTTPS-only leaves the block off when the preference is off",
       !nion_https_only_blocks_http(FALSE, "http://example.com/path"));
    ok("HTTPS-only does not block HTTPS",
       !nion_https_only_blocks_http(TRUE, "https://example.com/"));
    ok("HTTPS-only leaves .onion on HTTP",
       !nion_https_only_blocks_http(TRUE,
           "http://duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion/"));

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
