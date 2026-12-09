/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the per-page resource report (v2.3.14, feature 2).
 *
 * This feature's whole risk is a number that reads as knowledge but is not.
 * "21 requests" is only honest if the counting rule is exactly what the words
 * say, so most of these tests are about what must NOT be counted, and about the
 * case order that made the first attempt lie: requests arrive before the page's
 * own host is known.
 */

#include <glib.h>
#include <string.h>

#include "page-resources.h"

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

/* The claim words must never appear: this measurement cannot support them. */
static gboolean
claims_too_much(const gchar *text)
{
    static const gchar *forbidden[] = { "byte", "kb", "mb", "blocked",
                                        "mime", "content-type", "saved" };
    gchar *lower = g_utf8_strdown(text, -1);
    gboolean found = FALSE;
    for (guint i = 0; i < G_N_ELEMENTS(forbidden); i++) {
        if (strstr(lower, forbidden[i])) {
            found = TRUE;
            break;
        }
    }
    g_free(lower);
    return found;
}

static void
test_empty_is_not_zero(void)
{
    NionPageResources *resources = nion_page_resources_new();
    ok(nion_page_resources_total(resources) == 0, "fresh report: total is 0");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary != NULL && g_strcmp0(summary, "Not measured yet.") == 0,
       "fresh report says it was not measured, not that the page asked for nothing");
    ok(!claims_too_much(summary), "fresh report claims nothing extra");
    g_free(summary);

    ok(nion_page_resources_other_hosts(resources) == NULL,
       "fresh report has no other hosts");
    nion_page_resources_free(resources);
}

static void
test_single_host_page(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://example.com/index.html");

    nion_page_resources_note_request(resources, "https://example.com/index.html");
    nion_page_resources_note_request(resources, "https://example.com/style.css");
    nion_page_resources_note_request(resources, "https://example.com/pic.png");

    ok(nion_page_resources_total(resources) == 3, "single host: three requests counted");
    ok(nion_page_resources_first_party(resources) == 3, "single host: all first-party");
    ok(nion_page_resources_third_party(resources) == 0, "single host: nothing third-party");
    ok(nion_page_resources_host_count(resources) == 1, "single host: one host seen");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "3 requests") != NULL,
       "single host: summary states the count");
    ok(summary && strstr(summary, "all to example.com") != NULL,
       "single host: summary names the host instead of a bare number");
    ok(!claims_too_much(summary), "single host: no claim about bytes or blocked requests");
    g_free(summary);

    ok(nion_page_resources_other_hosts(resources) == NULL,
       "single host: no other-host line");
    nion_page_resources_free(resources);
}

static void
test_third_parties_are_separated(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://example.com/");

    nion_page_resources_note_request(resources, "https://example.com/page");
    nion_page_resources_note_request(resources, "https://cdn.example.net/a.js");
    nion_page_resources_note_request(resources, "https://cdn.example.net/b.js");
    nion_page_resources_note_request(resources, "https://tracker.example.org/t.gif");

    ok(nion_page_resources_total(resources) == 4, "third parties: four requests");
    ok(nion_page_resources_first_party(resources) == 1, "third parties: one first-party");
    ok(nion_page_resources_third_party(resources) == 3, "third parties: three elsewhere");
    ok(nion_page_resources_host_count(resources) == 3, "third parties: three hosts");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "4 requests") != NULL,
       "third parties: summary states the count");
    ok(summary && strstr(summary, "3 from 2 other hosts") != NULL,
       "third parties: summary states how many came from how many other hosts");
    g_free(summary);

    gchar *others = nion_page_resources_other_hosts(resources);
    ok(others && strstr(others, "cdn.example.net") != NULL,
       "third parties: the CDN is named");
    ok(others && strstr(others, "tracker.example.org") != NULL,
       "third parties: the tracker is named");
    ok(others && strstr(others, "example.com") == NULL,
       "third parties: the page's own host is not listed as third-party");
    g_free(others);

    nion_page_resources_free(resources);
}

static void
test_host_comparison_is_forgiving(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://Example.COM/");

    /* Same host, spelled differently by different resources: scheme casing,
     * trailing dot, uppercase. A count that treats these as three hosts would
     * report three "other hosts" for a single-server page. */
    nion_page_resources_note_request(resources, "https://example.com/a");
    nion_page_resources_note_request(resources, "HTTPS://EXAMPLE.COM/b");
    nion_page_resources_note_request(resources, "https://example.com./c");

    ok(nion_page_resources_host_count(resources) == 1,
       "forgiving comparison: one host, not three");
    ok(nion_page_resources_first_party(resources) == 3,
       "forgiving comparison: all three counted as the page's own host");
    ok(nion_page_resources_third_party(resources) == 0,
       "forgiving comparison: nothing reported as third-party");

    nion_page_resources_free(resources);
}

static void
test_embedded_data_is_not_a_host(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://example.com/");

    nion_page_resources_note_request(resources, "https://example.com/page");
    nion_page_resources_note_request(resources,
        "data:image/svg+xml;utf8,<svg xmlns=\"http://www.w3.org/2000/svg\"/>");
    nion_page_resources_note_request(resources, "blob:https://example.com/uuid-here");
    nion_page_resources_note_request(resources, "about:blank");
    nion_page_resources_note_request(resources, "");

    /* Real pages do this a lot: one Wikipedia article carried several data:
     * images. Counting them would inflate a number that claims to describe
     * network hosts. */
    ok(nion_page_resources_total(resources) == 1,
       "embedded data URLs are not counted as network requests");
    ok(nion_page_resources_host_count(resources) == 1,
       "embedded data URLs do not create a host");

    nion_page_resources_free(resources);
}

static void
test_order_independence(void)
{
    /* The first attempt at this feature got it wrong exactly here: at
     * LOAD_STARTED the view can still report the previous address, so the page
     * host was set too late (or to the wrong value) and every request looked
     * third-party. Classification is therefore computed on read. */
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, NULL);

    nion_page_resources_note_request(resources, "https://example.com/page");
    nion_page_resources_note_request(resources, "https://cdn.example.net/a.js");

    ok(nion_page_resources_total(resources) == 2, "order: both requests counted");
    ok(nion_page_resources_first_party(resources) == 0,
       "order: before the page host is known, nothing is claimed as first-party");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && g_strcmp0(summary, "Not measured yet.") == 0,
       "order: with counts but no page host, no number is reported");
    ok(nion_page_resources_other_hosts(resources) == NULL,
       "order: with counts but no page host, no host list is offered");
    g_free(summary);

    /* Now the page host becomes known. The earlier counts must reclassify. */
    nion_page_resources_reset(resources, "https://example.com/article");
    nion_page_resources_note_request(resources, "https://example.com/article");
    nion_page_resources_note_request(resources, "https://example.com/style.css");
    nion_page_resources_note_request(resources, "https://cdn.example.net/a.js");

    ok(nion_page_resources_first_party(resources) == 2,
       "order: once the host is known, its requests are first-party");
    ok(nion_page_resources_third_party(resources) == 1,
       "order: the CDN is the only third-party request");

    nion_page_resources_free(resources);
}

static void
test_reset_forgets_previous_page(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://first.example/");
    nion_page_resources_note_request(resources, "https://first.example/a");
    nion_page_resources_note_request(resources, "https://tracker.example/t");

    nion_page_resources_reset(resources, "https://second.example/");
    ok(nion_page_resources_total(resources) == 0,
       "reset: the previous page's requests are gone");

    gchar *others = nion_page_resources_other_hosts(resources);
    ok(others == NULL, "reset: the previous page's hosts are gone");
    g_free(others);

    nion_page_resources_note_request(resources, "https://second.example/b");
    ok(nion_page_resources_total(resources) == 1, "reset: counting starts again");
    ok(nion_page_resources_first_party(resources) == 1,
       "reset: the new page host is the baseline");
    nion_page_resources_free(resources);
}

static void
test_singular_wording(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://example.com/");
    nion_page_resources_note_request(resources, "https://example.com/only");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "1 request,") != NULL,
       "singular: one request is not written as requests");
    g_free(summary);

    nion_page_resources_note_request(resources, "https://other.example/x");
    summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "1 from 1 other host.") != NULL,
       "singular: one other host is not written as hosts");
    g_free(summary);

    nion_page_resources_free(resources);
}

static void
test_host_list_is_capped(void)
{
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://example.com/");
    nion_page_resources_note_request(resources, "https://example.com/");

    for (gint i = 0; i < 9; i++) {
        gchar *uri = g_strdup_printf("https://host%d.example/x", i);
        nion_page_resources_note_request(resources, uri);
        g_free(uri);
    }

    gchar *others = nion_page_resources_other_hosts(resources);
    ok(others != NULL, "cap: other hosts are listed");
    if (others) {
        ok(strstr(others, "and 3 more") != NULL,
           "cap: the remainder is stated as a number instead of truncated silently");
        ok(strstr(others, "host0.example") != NULL,
           "cap: the first host is shown");
        ok(strstr(others, "host8.example") == NULL,
           "cap: the list stops at the limit");
    }
    g_free(others);

    nion_page_resources_free(resources);
}

static void
test_page_host_arrives_late(void)
{
    /* The real sequence in the window: counting starts at LOAD_STARTED, when
     * the address can still be the previous page's, and the page host only
     * becomes trustworthy at LOAD_COMMITTED. Naming the page must not throw
     * away what was already counted, only reclassify it. */
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, "https://previous.example/old");
    nion_page_resources_note_request(resources, "https://previous.example/old");

    /* New navigation: counts start over, the old host must not survive. */
    nion_page_resources_reset(resources, NULL);
    nion_page_resources_note_request(resources, "https://new.example/page");
    nion_page_resources_note_request(resources, "https://cdn.example.net/a.js");
    ok(nion_page_resources_total(resources) == 2,
       "late host: requests collected before the commit are kept");

    nion_page_resources_set_page_uri(resources, "https://new.example/page");
    ok(nion_page_resources_total(resources) == 2,
       "late host: naming the page keeps the counts");
    ok(nion_page_resources_first_party(resources) == 1,
       "late host: the document and its own host match");
    ok(nion_page_resources_third_party(resources) == 1,
       "late host: the CDN is third-party");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "1 from 1 other host.") != NULL,
       "late host: final summary is the classified one");
    g_free(summary);

    nion_page_resources_free(resources);
}

static void
test_uncommitted_navigation_reports_nothing(void)
{
    /* The sequence measured in the real window on 2026-12-09, with a stand-in Tor
     * that never answers on its SOCKS port:
     *
     *   load-changed event=0 uri=https://example.com/
     *   load-failed  event=0 uri=https://example.com/ (proxy connection refused)
     *   load-changed event=3 uri=            <-- FINISHED, empty address
     *
     * The main request is counted at STARTED, COMMITTED never arrives, and the
     * window test caught the panel answering "1 request to 1 host." for a page
     * that never existed. LOAD_FINISHED is not evidence that a page exists. */
    NionPageResources *resources = nion_page_resources_new();
    nion_page_resources_reset(resources, NULL);
    nion_page_resources_note_request(resources, "https://example.com/");

    ok(nion_page_resources_total(resources) == 1, "uncommitted: the request was counted");
    ok(nion_page_resources_first_party(resources) == 0,
       "uncommitted: nothing is called first-party without a page");
    ok(nion_page_resources_third_party(resources) == 0,
       "uncommitted: nothing is called third-party without a page");

    gchar *summary = nion_page_resources_summary(resources);
    ok(summary && g_strcmp0(summary, "Not measured yet.") == 0,
       "uncommitted: a navigation that never committed is not given a number");
    ok(nion_page_resources_other_hosts(resources) == NULL,
       "uncommitted: a navigation that never committed names no hosts");
    g_free(summary);

    /* A navigation that does commit must still report the same counts, so the
     * guard must not swallow real measurements. */
    nion_page_resources_set_page_uri(resources, "https://example.com/");
    summary = nion_page_resources_summary(resources);
    ok(summary && strstr(summary, "1 request, all to example.com.") != NULL,
       "uncommitted: once the page is named, the count is reported and classified");
    g_free(summary);

    nion_page_resources_free(resources);
}

int
main(void)
{
    test_empty_is_not_zero();
    test_single_host_page();
    test_third_parties_are_separated();
    test_host_comparison_is_forgiving();
    test_embedded_data_is_not_a_host();
    test_order_independence();
    test_reset_forgets_previous_page();
    test_singular_wording();
    test_host_list_is_capped();
    test_page_host_arrives_late();
    test_uncommitted_navigation_reports_nothing();

    g_printerr("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
