/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Jeannes Bryan */

#include <glib.h>
#include <string.h>

#include "page-resources.h"

/* Per-page resource report (v2.3.14, feature 2).
 *
 * Storage is one count per host, plus the host of the page. Nothing else is
 * kept: no URIs, no timings, no sizes. A count per host is enough to answer
 * "who did this page talk to, and how often", and it is the smallest thing that
 * answers it.
 *
 * Classification is computed on read (see the header for why), so a page host
 * that only becomes known after the first request still classifies correctly.
 */

#define NION_PAGE_RESOURCES_HOST_LIMIT 6

struct _NionPageResources {
    /* host (lowercase, no trailing dot) -> count, as GUINT_TO_POINTER. */
    GHashTable *hosts;
    gchar *page_host;
};

/* Extract a comparable host from a request URI. Returns NULL when the URI has
 * no host, which is exactly the case for data:, blob: and about:. */
static gchar *
host_of(const gchar *uri)
{
    if (!uri || !*uri)
        return NULL;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_NONE, &error);
    if (!parsed) {
        g_clear_error(&error);
        return NULL;
    }

    const gchar *host = g_uri_get_host(parsed);
    gchar *result = NULL;

    if (host && *host) {
        result = g_utf8_strdown(host, -1);
        /* A trailing dot is the root form of the same name. Keeping it would
         * split "example.com" and "example.com." into two hosts. */
        gsize length = strlen(result);
        while (length > 0 && result[length - 1] == '.')
            result[--length] = '\0';
        if (length == 0) {
            g_free(result);
            result = NULL;
        }
    }

    g_uri_unref(parsed);
    return result;
}

NionPageResources *
nion_page_resources_new(void)
{
    NionPageResources *resources = g_new0(NionPageResources, 1);
    resources->hosts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    resources->page_host = NULL;
    return resources;
}

void
nion_page_resources_free(NionPageResources *resources)
{
    if (!resources)
        return;
    g_clear_pointer(&resources->hosts, g_hash_table_destroy);
    g_clear_pointer(&resources->page_host, g_free);
    g_free(resources);
}

void
nion_page_resources_reset(NionPageResources *resources, const gchar *page_uri)
{
    if (!resources)
        return;
    g_hash_table_remove_all(resources->hosts);
    g_clear_pointer(&resources->page_host, g_free);
    if (page_uri)
        resources->page_host = host_of(page_uri);
}

void
nion_page_resources_set_page_uri(NionPageResources *resources, const gchar *page_uri)
{
    if (!resources)
        return;
    g_clear_pointer(&resources->page_host, g_free);
    if (page_uri)
        resources->page_host = host_of(page_uri);
}

void
nion_page_resources_note_request(NionPageResources *resources, const gchar *uri)
{
    if (!resources)
        return;

    gchar *host = host_of(uri);
    if (!host)
        return;

    guint count = GPOINTER_TO_UINT(g_hash_table_lookup(resources->hosts, host));
    g_hash_table_insert(resources->hosts, host, GUINT_TO_POINTER(count + 1));
}

guint
nion_page_resources_total(const NionPageResources *resources)
{
    if (!resources)
        return 0;

    guint total = 0;
    GHashTableIter iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, resources->hosts);
    while (g_hash_table_iter_next(&iter, &key, &value))
        total += GPOINTER_TO_UINT(value);
    return total;
}

guint
nion_page_resources_host_count(const NionPageResources *resources)
{
    if (!resources)
        return 0;
    return g_hash_table_size(resources->hosts);
}

guint
nion_page_resources_first_party(const NionPageResources *resources)
{
    if (!resources || !resources->page_host)
        return 0;
    return GPOINTER_TO_UINT(
        g_hash_table_lookup(resources->hosts, resources->page_host));
}

guint
nion_page_resources_third_party(const NionPageResources *resources)
{
    /* "Other host" is a comparison, and there is nothing to compare against
     * until the page's own host is known. Returning total - first here would
     * report every request as third-party, which is a claim the measurement
     * cannot support. */
    if (!resources || !resources->page_host)
        return 0;

    guint total = nion_page_resources_total(resources);
    guint first = nion_page_resources_first_party(resources);
    return total >= first ? total - first : 0;
}

static const gchar *
requests_word(guint n)
{
    return n == 1 ? "request" : "requests";
}

static const gchar *
hosts_word(guint n)
{
    return n == 1 ? "host" : "hosts";
}

/* Number of distinct hosts that are not the page's own. */
static guint
other_host_count(const NionPageResources *resources)
{
    if (!resources)
        return 0;
    guint hosts = g_hash_table_size(resources->hosts);
    if (resources->page_host && g_hash_table_contains(resources->hosts, resources->page_host))
        return hosts - 1;
    return hosts;
}

gchar *
nion_page_resources_summary(const NionPageResources *resources)
{
    if (!resources)
        return g_strdup("Not measured yet.");

    guint total = nion_page_resources_total(resources);
    if (total == 0)
        return g_strdup("Not measured yet.");

    /* A count without a page is not a measurement of a page. Measured
     * 2026-12-09 in this window: a navigation that fails at the SOCKS proxy
     * still delivers LOAD_FINISHED (event=3) after the main request has already
     * been counted, and LOAD_COMMITTED never arrives — so `page_host` is NULL
     * and the view reports an empty address. The report used to say
     * "1 request to 1 host." there, which is a number for a page that never
     * existed. That is the exact claim this feature must not make.
     *
     * The counts are still kept (nion_page_resources_set_page_uri only renames
     * the page), so a navigation that does commit reports them classified. */
    if (!resources->page_host)
        return g_strdup("Not measured yet.");

    guint third = nion_page_resources_third_party(resources);

    if (third > 0) {
        guint others = other_host_count(resources);
        return g_strdup_printf("%u %s, %u from %u other %s.", total,
                               requests_word(total), third, others,
                               hosts_word(others));
    }

    /* Every request went to the page's own host. Saying so is more useful than
     * a bare count, and it is a claim the counts support. */
    return g_strdup_printf("%u %s, all to %s.", total,
                           requests_word(total), resources->page_host);
}

static gint
compare_hosts(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(const gchar *const *)a, *(const gchar *const *)b);
}

gchar *
nion_page_resources_other_hosts(const NionPageResources *resources)
{
    /* Same rule as the summary: "other" is a comparison against the page's own
     * host, so a navigation that never named a page has no list to give. */
    if (!resources || !resources->page_host ||
        g_hash_table_size(resources->hosts) == 0)
        return NULL;

    GPtrArray *names = g_ptr_array_new();
    GHashTableIter iter;
    gpointer key = NULL;
    gpointer value = NULL;
    g_hash_table_iter_init(&iter, resources->hosts);
    while (g_hash_table_iter_next(&iter, &key, &value)) {
        const gchar *host = key;
        if (resources->page_host && g_strcmp0(host, resources->page_host) == 0)
            continue;
        g_ptr_array_add(names, (gpointer)host);
    }

    if (names->len == 0) {
        g_ptr_array_free(names, TRUE);
        return NULL;
    }

    g_ptr_array_sort(names, compare_hosts);

    GString *out = g_string_new(NULL);
    guint shown = 0;
    for (guint i = 0; i < names->len && shown < NION_PAGE_RESOURCES_HOST_LIMIT; i++) {
        if (shown > 0)
            g_string_append(out, ", ");
        g_string_append(out, (const gchar *)g_ptr_array_index(names, i));
        shown++;
    }
    if (names->len > shown)
        g_string_append_printf(out, ", and %u more", names->len - shown);

    g_ptr_array_free(names, TRUE);
    return g_string_free(out, FALSE);
}
