/* Copyright (C) 2026 Jeannes Bryan */

#include "navigation.h"
#include "types.h"
#include <gio/gio.h>
#include <string.h>

/* Pure URI/host predicates & validation (extracted from src/main.c, Phase 1, NiOn 2.0.0). */

gboolean nion_looks_like_host_port(const gchar *text)
{
    if (!text || !*text || strpbrk(text, " \t\r\n"))
        return FALSE;

    const gchar *colon = strchr(text, ':');
    if (!colon || colon == text)
        return FALSE;

    /* Keep common host:port input such as localhost:8080 and
     * example.com:8443 from being mistaken for a URI scheme. */
    gchar *host = g_strndup(text, (gsize)(colon - text));
    gboolean hostish = g_ascii_strcasecmp(host, "localhost") == 0 || strchr(host, '.') != NULL;
    g_free(host);
    if (!hostish)
        return FALSE;

    const gchar *p = colon + 1;
    if (!g_ascii_isdigit(*p))
        return FALSE;
    while (g_ascii_isdigit(*p))
        p++;

    return *p == '\0' || *p == '/' || *p == '?' || *p == '#';
}

gboolean nion_string_has_scheme(const gchar *text)
{
    if (!text || !g_ascii_isalpha(text[0]) || nion_looks_like_host_port(text))
        return FALSE;

    for (const gchar *p = text + 1; *p; p++) {
        if (*p == ':')
            return TRUE;
        if (!(g_ascii_isalnum(*p) || *p == '+' || *p == '-' || *p == '.'))
            return FALSE;
    }

    return FALSE;
}

gboolean nion_ipv4_bytes_are_private(const guint8 *bytes)
{
    if (!bytes)
        return FALSE;

    /* Unspecified/current-network, RFC1918, loopback, carrier-grade NAT,
     * link-local, benchmarking, multicast and reserved space. NiOn is a
     * Tor-only web browser, not a local-network browser. */
    if (bytes[0] == 0 ||
        bytes[0] == 10 ||
        bytes[0] == 127 ||
        (bytes[0] == 100 && bytes[1] >= 64 && bytes[1] <= 127) ||
        (bytes[0] == 169 && bytes[1] == 254) ||
        (bytes[0] == 172 && bytes[1] >= 16 && bytes[1] <= 31) ||
        (bytes[0] == 192 && bytes[1] == 168) ||
        (bytes[0] == 198 && (bytes[1] == 18 || bytes[1] == 19)) ||
        bytes[0] >= 224)
        return TRUE;

    return FALSE;
}

gboolean nion_ipv6_bytes_are_private(const guint8 *bytes)
{
    if (!bytes)
        return FALSE;

    gboolean all_zero = TRUE;
    for (guint i = 0; i < 16; i++) {
        if (bytes[i] != 0) {
            all_zero = FALSE;
            break;
        }
    }
    if (all_zero)
        return TRUE;

    /* ::1 */
    gboolean loopback = TRUE;
    for (guint i = 0; i < 15; i++) {
        if (bytes[i] != 0) {
            loopback = FALSE;
            break;
        }
    }
    if (loopback && bytes[15] == 1)
        return TRUE;

    /* fc00::/7 (ULA), fe80::/10 (link-local), ff00::/8 (multicast). */
    if ((bytes[0] & 0xfe) == 0xfc ||
        (bytes[0] == 0xfe && (bytes[1] & 0xc0) == 0x80) ||
        bytes[0] == 0xff)
        return TRUE;

    /* IPv4-mapped IPv6 ::ffff:a.b.c.d */
    gboolean mapped = TRUE;
    for (guint i = 0; i < 10; i++) {
        if (bytes[i] != 0) {
            mapped = FALSE;
            break;
        }
    }
    if (mapped && bytes[10] == 0xff && bytes[11] == 0xff)
        return nion_ipv4_bytes_are_private(bytes + 12);

    return FALSE;
}

/* DNS names are compared without a trailing dot, and IPv6 literals without the
 * URI brackets. "localhost." and "[::1]" are the same destinations as
 * "localhost" and "::1". */
static gchar *nion_canonical_host(const gchar *host)
{
    if (!host || !*host)
        return NULL;

    const gchar *start = host;
    gsize len = strlen(host);
    if (len >= 2 && host[0] == '[' && host[len - 1] == ']') {
        start = host + 1;
        len -= 2;
    }

    gchar *lower = g_ascii_strdown(start, (gssize)len);
    while (*lower) {
        gsize n = strlen(lower);
        if (n == 0 || lower[n - 1] != '.')
            break;
        lower[n - 1] = '\0';
    }
    return lower;
}

/* Parse one inet_aton component: decimal, octal with a leading 0, or hex with
 * a leading 0x. Returns FALSE when the text is not a whole number in range. */
static gboolean nion_parse_ipv4_part(const gchar *text, guint64 max, guint64 *out)
{
    if (!text || !*text || !out)
        return FALSE;

    guint base = 10;
    const gchar *p = text;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
        if (!*p)
            return FALSE;
    } else if (p[0] == '0' && p[1] != '\0') {
        base = 8;
    }

    guint64 value = 0;
    for (; *p; p++) {
        gint digit;
        if (*p >= '0' && *p <= '9')
            digit = *p - '0';
        else if (base == 16 && *p >= 'a' && *p <= 'f')
            digit = *p - 'a' + 10;
        else if (base == 16 && *p >= 'A' && *p <= 'F')
            digit = *p - 'A' + 10;
        else
            return FALSE;
        if ((guint)digit >= base)
            return FALSE;
        if (value > (G_MAXUINT64 - (guint)digit) / base)
            return FALSE;
        value = value * base + (guint)digit;
        if (value > max)
            return FALSE;
    }

    *out = value;
    return TRUE;
}

/* g_inet_address_new_from_string() accepts only the canonical dotted quad.
 * Browsers and libc also accept 127.1, 2130706433, 0x7f000001 and 0177.0.0.1,
 * and those names resolve to loopback on this class of system. */
static gboolean nion_ipv4_text_is_private(const gchar *host)
{
    if (!host || !*host)
        return FALSE;

    gchar **parts = g_strsplit(host, ".", 5);
    guint n = 0;
    while (parts[n])
        n++;
    if (n < 1 || n > 4) {
        g_strfreev(parts);
        return FALSE;
    }

    guint64 part[4] = {0, 0, 0, 0};
    guint64 max_last = (n == 1) ? 0xffffffffULL
                     : (n == 2) ? 0xffffffULL
                     : (n == 3) ? 0xffffULL
                     : 0xffULL;
    for (guint i = 0; i < n; i++) {
        guint64 max = (i + 1 == n) ? max_last : 0xffULL;
        if (!nion_parse_ipv4_part(parts[i], max, &part[i])) {
            g_strfreev(parts);
            return FALSE;
        }
    }
    g_strfreev(parts);

    guint32 packed;
    if (n == 1)
        packed = (guint32)part[0];
    else if (n == 2)
        packed = ((guint32)part[0] << 24) | (guint32)part[1];
    else if (n == 3)
        packed = ((guint32)part[0] << 24) | ((guint32)part[1] << 16) | (guint32)part[2];
    else
        packed = ((guint32)part[0] << 24) | ((guint32)part[1] << 16) |
                 ((guint32)part[2] << 8) | (guint32)part[3];

    guint8 bytes[4] = {
        (guint8)((packed >> 24) & 0xff),
        (guint8)((packed >> 16) & 0xff),
        (guint8)((packed >> 8) & 0xff),
        (guint8)(packed & 0xff)
    };
    return nion_ipv4_bytes_are_private(bytes);
}

gboolean nion_host_is_local_or_private(const gchar *host)
{
    gchar *lower = nion_canonical_host(host);
    if (!lower || !*lower) {
        g_free(lower);
        return TRUE;
    }

    /* A zone identifier is a link-local construct (fe80::1%eth0). */
    if (strchr(lower, '%')) {
        g_free(lower);
        return TRUE;
    }

    gboolean local_name =
        g_str_equal(lower, "localhost") ||
        g_str_has_suffix(lower, ".localhost") ||
        g_str_has_suffix(lower, ".local") ||
        g_str_has_suffix(lower, ".lan") ||
        g_str_equal(lower, "home.arpa") ||
        g_str_has_suffix(lower, ".home.arpa");

    if (local_name) {
        g_free(lower);
        return TRUE;
    }

    if (nion_ipv4_text_is_private(lower)) {
        g_free(lower);
        return TRUE;
    }

    GInetAddress *address = g_inet_address_new_from_string(lower);
    g_free(lower);
    if (!address)
        return FALSE;

    const guint8 *bytes = g_inet_address_to_bytes(address);
    gboolean blocked = g_inet_address_get_family(address) == G_SOCKET_FAMILY_IPV4
        ? nion_ipv4_bytes_are_private(bytes)
        : nion_ipv6_bytes_are_private(bytes);

    g_object_unref(address);
    return blocked;
}

gboolean nion_host_is_onion(const gchar *host)
{
    gchar *lower = nion_canonical_host(host);
    if (!lower)
        return FALSE;

    gboolean result = g_str_has_suffix(lower, ".onion");
    g_free(lower);
    return result;
}

gboolean nion_is_valid_v3_onion_host(const gchar *host)
{
    gchar *lower = nion_canonical_host(host);
    if (!lower)
        return FALSE;

    if (!g_str_has_suffix(lower, ".onion")) {
        g_free(lower);
        return FALSE;
    }

    gsize host_len = strlen(lower);
    if (host_len <= 6) {
        g_free(lower);
        return FALSE;
    }

    gchar *suffix = lower + host_len - 6; /* points to .onion */
    gchar *label_start = suffix;
    while (label_start > lower && *(label_start - 1) != '.')
        label_start--;

    gsize label_len = (gsize)(suffix - label_start);
    if (label_len != 56) {
        g_free(lower);
        return FALSE;
    }

    for (gsize i = 0; i < label_len; i++) {
        gchar c = label_start[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'))) {
            g_free(lower);
            return FALSE;
        }
    }

    g_free(lower);
    return TRUE;
}

gboolean nion_uri_is_onion(const gchar *uri)
{
    if (!uri)
        return FALSE;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return FALSE;
    }

    gboolean result = nion_host_is_onion(g_uri_get_host(parsed));
    g_uri_unref(parsed);
    return result;
}

gboolean nion_uri_is_http_clearnet(const gchar *uri)
{
    if (!uri || !*uri || nion_uri_is_onion(uri))
        return FALSE;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return FALSE;
    }

    const gchar *scheme = g_uri_get_scheme(parsed);
    const gchar *host = g_uri_get_host(parsed);
    gboolean ok = scheme && host && *host && g_ascii_strcasecmp(scheme, "http") == 0;
    g_uri_unref(parsed);
    return ok;
}

gboolean nion_uri_is_https_clearnet(const gchar *uri)
{
    if (!uri || !*uri || nion_uri_is_onion(uri))
        return FALSE;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return FALSE;
    }

    const gchar *scheme = g_uri_get_scheme(parsed);
    gboolean ok = scheme && g_ascii_strcasecmp(scheme, "https") == 0;
    g_uri_unref(parsed);
    return ok;
}

gboolean
nion_https_only_blocks_http(gboolean https_only, const gchar *uri)
{
    return https_only && nion_uri_is_http_clearnet(uri);
}

/* HTTPS-only upgrade (v2.1 #5): return the https:// twin of a clearnet
 * http:// URI (scheme swapped, default port normalised), or NULL when the
 * URI is not a plain-clearnet-http URL that can be upgraded. .onion services
 * (plain http by design, but end-to-end inside Tor) are never upgraded. */
gchar *nion_https_upgrade_uri(const gchar *uri)
{
    if (!uri || !*uri || !nion_uri_is_http_clearnet(uri))
        return NULL;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return NULL;
    }

    const gchar *host = g_uri_get_host(parsed);
    const gchar *userinfo = g_uri_get_userinfo(parsed);
    const gchar *path = g_uri_get_path(parsed);
    const gchar *query = g_uri_get_query(parsed);
    const gchar *fragment = g_uri_get_fragment(parsed);
    gint port = g_uri_get_port(parsed);

    GString *upgraded = g_string_new("https://");
    if (userinfo && *userinfo) {
        g_string_append(upgraded, userinfo);
        g_string_append_c(upgraded, '@');
    }
    if (host && *host) {
        /* g_uri_get_host() strips the URI brackets. An IPv6 literal is not a
         * legal host without them: https://2001:db8::1/ is a parse error. */
        if (strchr(host, ':')) {
            g_string_append_c(upgraded, '[');
            g_string_append(upgraded, host);
            g_string_append_c(upgraded, ']');
        } else {
            g_string_append(upgraded, host);
        }
    }
    if (port >= 0 && port != 80 && port != 443)
        g_string_append_printf(upgraded, ":%d", port);
    g_string_append(upgraded, (path && *path) ? path : "/");
    if (query && *query) {
        g_string_append_c(upgraded, '?');
        g_string_append(upgraded, query);
    }
    if (fragment && *fragment) {
        g_string_append_c(upgraded, '#');
        g_string_append(upgraded, fragment);
    }

    g_uri_unref(parsed);
    return g_string_free(upgraded, FALSE);
}

gboolean nion_scheme_is_internal_only(const gchar *scheme)
{
    if (!scheme || !*scheme)
        return FALSE;

    const gchar *blocked[] = {
        "file", "javascript", "data", "blob", "about", "nion"
    };
    for (guint i = 0; i < G_N_ELEMENTS(blocked); i++) {
        if (g_ascii_strcasecmp(scheme, blocked[i]) == 0)
            return TRUE;
    }
    return FALSE;
}

gchar *nion_external_protocol_scheme(const gchar *uri)
{
    if (!uri || !*uri || strlen(uri) > NION_MAX_SAVED_URI_BYTES)
        return NULL;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        g_clear_error(&error);
        return NULL;
    }

    const gchar *scheme = g_uri_get_scheme(parsed);
    gchar *result = NULL;
    if (scheme && *scheme &&
        g_ascii_strcasecmp(scheme, "http") != 0 &&
        g_ascii_strcasecmp(scheme, "https") != 0 &&
        !nion_scheme_is_internal_only(scheme))
        result = g_ascii_strdown(scheme, -1);

    g_uri_unref(parsed);
    return result;
}

gboolean nion_validate_uri(const gchar *uri, gchar **message)
{
    if (message)
        *message = NULL;

    if (!uri || !*uri) {
        if (message)
            *message = g_strdup("The address is empty.");
        return FALSE;
    }

    if (g_str_equal(uri, "about:blank"))
        return TRUE;

    GError *error = NULL;
    GUri *parsed = g_uri_parse(uri, G_URI_FLAGS_PARSE_RELAXED, &error);
    if (!parsed) {
        if (message)
            *message = g_strdup_printf("Invalid address: %s",
                                       error ? error->message : "could not parse URI");
        g_clear_error(&error);
        return FALSE;
    }

    const gchar *scheme = g_uri_get_scheme(parsed);
    const gchar *host = g_uri_get_host(parsed);

    if (!scheme || !(g_ascii_strcasecmp(scheme, "http") == 0 ||
                     g_ascii_strcasecmp(scheme, "https") == 0)) {
        if (message)
            *message = g_strdup("NiOn only opens http:// and https:// web addresses.");
        g_uri_unref(parsed);
        return FALSE;
    }

    if (!host || !*host) {
        if (message)
            *message = g_strdup("The web address does not contain a valid hostname.");
        g_uri_unref(parsed);
        return FALSE;
    }

    if (nion_host_is_local_or_private(host)) {
        if (message)
            *message = g_strdup(
                "Local, private, link-local, multicast, and reserved network addresses are blocked "
                "by NiOn's Tor-only privacy policy.");
        g_uri_unref(parsed);
        return FALSE;
    }

    if (nion_host_is_onion(host) && !nion_is_valid_v3_onion_host(host)) {
        if (message)
            *message = g_strdup(
                "Invalid .onion address. NiOn accepts Tor v3 onion addresses "
                "with a 56-character base32 service label before .onion.");
        g_uri_unref(parsed);
        return FALSE;
    }

    g_uri_unref(parsed);
    return TRUE;
}
