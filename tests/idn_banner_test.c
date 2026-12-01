/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the visible IDN/homograph banner (v2.3.14).
 *
 * The banner exists because the first version of this notice lived in a border
 * colour and a tooltip, which is invisible unless the pointer happens to rest on
 * the address bar. So the tests are about the sentence, and there are three
 * things it must get right, all pulling in different directions:
 *
 *   - it must name the form that is actually resolved, otherwise it says
 *     "this looks odd" without saying where the user is going;
 *   - it must not appear for an ordinary ASCII host, because a warning that
 *     fires on normal addresses is a warning people learn to skip;
 *   - it must not call the site malicious. NiOn compared strings; it did not
 *     investigate anything, and a claim it cannot support is worse than silence.
 *
 * The verdicts come from the real detector (src/idn-guard.c), not from
 * hand-written structs, so a change in the detection rules reaches these tests.
 */

#include <glib.h>
#include <string.h>

#include "idn-banner.h"
#include "idn-guard.h"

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

static NionIdnVerdict *
inspect(const gchar *host)
{
    return nion_idn_inspect(host);
}

/* Words that would turn a string comparison into an accusation. */
static gboolean
claims_malice(const gchar *text)
{
    static const gchar *forbidden[] = { "malware", "virus", "dangerous",
                                        "phishing", "scam", "fraud",
                                        "criminal", "stolen" };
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

/* The one rule every banner must obey: it names the ASCII form that the
 * resolver will use. Without it the line describes a feeling, not a host. */
static void
check_names_resolved_form(const gchar *host, const gchar *what)
{
    NionIdnVerdict *verdict = inspect(host);
    gchar *text = nion_idn_banner_text(verdict);

    if (!text) {
        ok(FALSE, what);
        nion_idn_verdict_free(verdict);
        return;
    }

    ok(verdict->ascii && *verdict->ascii && strstr(text, verdict->ascii) != NULL,
       what);

    nion_idn_verdict_free(verdict);
    g_free(text);
}

static void
test_plain_hosts_stay_silent(void)
{
    struct {
        const gchar *host;
        const gchar *what;
    } cases[] = {
        { "example.com", "plain host: no banner" },
        { "a.b.c.example.org", "plain multi-label host: no banner" },
        { "127.0.0.1", "IPv4 literal: no banner" },
        { "", "empty host: no banner" },
    };

    for (guint i = 0; i < G_N_ELEMENTS(cases); i++) {
        NionIdnVerdict *verdict = inspect(cases[i].host);
        gchar *text = nion_idn_banner_text(verdict);
        ok(text == NULL, cases[i].what);
        ok(nion_idn_banner_style(verdict) == NULL, cases[i].what);
        g_free(text);
        nion_idn_verdict_free(verdict);
    }

    /* A NULL verdict is what a caller passes before anything is loaded. */
    ok(nion_idn_banner_text(NULL) == NULL, "NULL verdict: no banner");
    ok(nion_idn_banner_style(NULL) == NULL, "NULL verdict: no style");
}

static void
test_encoded_imitation_is_named(void)
{
    /* The address bar of an imitating page reads "xn--pple-43d.com": ASCII,
     * unreadable, and identical to a hundred other encoded names. That is
     * exactly the case where silence is not acceptable. */
    NionIdnVerdict *verdict = inspect("xn--pple-43d.com");
    ok(verdict->kind == NION_IDN_ENCODED, "encoded imitation: kind is ENCODED");
    ok(verdict->risk == NION_IDN_SUSPICIOUS, "encoded imitation: risk is SUSPICIOUS");

    gchar *text = nion_idn_banner_text(verdict);
    ok(text != NULL, "encoded imitation: banner exists");
    ok(nion_idn_banner_style(verdict) != NULL &&
           g_strcmp0(nion_idn_banner_style(verdict), "suspicious") == 0,
       "encoded imitation: style is suspicious");
    if (text) {
        ok(strstr(text, "not what it looks like") != NULL,
           "encoded imitation: says it is not what it looks like");
        ok(strstr(text, "xn--pple-43d.com") != NULL,
           "encoded imitation: names the resolved ASCII form");
        ok(verdict->unicode && strstr(text, verdict->unicode) != NULL,
           "encoded imitation: shows the decoded name");
        ok(strchr(text, '\n') == NULL,
           "encoded imitation: single line, it is one label in the toolbar");
        ok(!claims_malice(text), "encoded imitation: makes no accusation");
    }
    g_free(text);
    nion_idn_verdict_free(verdict);
    check_names_resolved_form("xn--pple-43d.com", "encoded imitation: names resolved form");
}

static void
test_unicode_imitation_is_named(void)
{
    /* Same attack typed or served as unicode: "аpple.com" with a Cyrillic
     * first letter. */
    NionIdnVerdict *verdict = inspect("\xd0\xb0pple.com");
    ok(verdict->kind == NION_IDN_UNICODE, "unicode imitation: kind is UNICODE");
    ok(verdict->risk == NION_IDN_SUSPICIOUS, "unicode imitation: risk is SUSPICIOUS");

    gchar *text = nion_idn_banner_text(verdict);
    ok(text != NULL, "unicode imitation: banner exists");
    ok(g_strcmp0(nion_idn_banner_style(verdict), "suspicious") == 0,
       "unicode imitation: style is suspicious");
    if (text) {
        ok(strstr(text, "not what it looks like") != NULL,
           "unicode imitation: says it is not what it looks like");
        ok(strstr(text, "xn--pple-43d.com") != NULL,
           "unicode imitation: names the resolved ASCII form");
        ok(strchr(text, '\n') == NULL, "unicode imitation: single line");
        ok(!claims_malice(text), "unicode imitation: makes no accusation");
    }
    g_free(text);
    nion_idn_verdict_free(verdict);
    check_names_resolved_form("\xd0\xb0pple.com", "unicode imitation: names resolved form");
}

static void
test_legitimate_idn_is_stated_not_warned(void)
{
    /* A real international name. It gets a line, because the ASCII form is not
     * readable, but it must not read like the imitation above: if both cases
     * shout the same sentence, the shouting means nothing. */
    NionIdnVerdict *verdict = inspect("m\xc3\xbcnchen.de");
    ok(verdict->kind == NION_IDN_UNICODE, "legitimate IDN: kind is UNICODE");
    ok(verdict->risk == NION_IDN_NOTICE, "legitimate IDN: risk is NOTICE");

    gchar *text = nion_idn_banner_text(verdict);
    ok(text != NULL, "legitimate IDN: a line is shown");
    ok(g_strcmp0(nion_idn_banner_style(verdict), "info") == 0,
       "legitimate IDN: style is info, not suspicious");
    if (text) {
        ok(strstr(text, "xn--mnchen-3ya.de") != NULL,
           "legitimate IDN: names the resolved ASCII form");
        ok(strstr(text, "not what it looks like") == NULL,
           "legitimate IDN: does not claim an imitation");
        ok(!claims_malice(text), "legitimate IDN: makes no accusation");
    }
    g_free(text);
    nion_idn_verdict_free(verdict);
    check_names_resolved_form("m\xc3\xbcnchen.de", "legitimate IDN: names resolved form");
}

static void
test_encoded_harmless_name_decodes(void)
{
    /* xn--mnchen-3ya.de is the same honest site as münchen.de, reached through
     * a copy-pasted address. The line should say what it decodes to, without
     * suggesting an imitation. */
    NionIdnVerdict *verdict = inspect("xn--mnchen-3ya.de");
    ok(verdict->kind == NION_IDN_ENCODED, "encoded harmless name: kind is ENCODED");
    ok(verdict->risk == NION_IDN_NOTICE, "encoded harmless name: risk is NOTICE");

    gchar *text = nion_idn_banner_text(verdict);
    ok(text != NULL, "encoded harmless name: a line is shown");
    if (text) {
        ok(strstr(text, "m\xc3\xbcnchen.de") != NULL,
           "encoded harmless name: decodes for the reader");
        ok(strstr(text, "xn--mnchen-3ya.de") != NULL,
           "encoded harmless name: keeps the form that is resolved");
        ok(strstr(text, "not what it looks like") == NULL,
           "encoded harmless name: does not claim an imitation");
    }
    g_free(text);
    nion_idn_verdict_free(verdict);
}

static void
test_degenerate_verdicts(void)
{
    /* A verdict with no name at all cannot be explained; a sentence with a hole
     * in it is worse than no sentence. */
    NionIdnVerdict empty = { 0 };
    empty.kind = NION_IDN_UNICODE;
    empty.risk = NION_IDN_SUSPICIOUS;
    ok(nion_idn_banner_text(&empty) == NULL,
       "verdict with no form at all: no banner");
    ok(g_strcmp0(nion_idn_banner_style(&empty), "suspicious") == 0,
       "verdict with no form at all: style still describes the risk");

    /* Encoded form only, no decoded one: the text must still say where it goes. */
    NionIdnVerdict encoded_only = { 0 };
    encoded_only.kind = NION_IDN_ENCODED;
    encoded_only.risk = NION_IDN_NOTICE;
    encoded_only.ascii = (gchar *)"xn--mnchen-3ya.de";
    gchar *text = nion_idn_banner_text(&encoded_only);
    ok(text != NULL && strstr(text, "xn--mnchen-3ya.de") != NULL,
       "encoded-only verdict: still names the host");
    g_free(text);

    /* Same text in both forms: printing it twice reads as a bug. */
    NionIdnVerdict same_both = { 0 };
    same_both.kind = NION_IDN_ENCODED;
    same_both.risk = NION_IDN_NOTICE;
    same_both.ascii = (gchar *)"xn--mnchen-3ya.de";
    same_both.unicode = (gchar *)"xn--mnchen-3ya.de";
    text = nion_idn_banner_text(&same_both);
    ok(text != NULL, "identical forms: a line is still shown");
    if (text) {
        const gchar *first = strstr(text, "xn--mnchen-3ya.de");
        ok(first != NULL && strstr(first + 1, "xn--mnchen-3ya.de") == NULL,
           "identical forms: the name is printed once, not twice");
    }
    g_free(text);

    /* SAFE must silence the banner even when a kind is set. */
    NionIdnVerdict safe_but_typed = { 0 };
    safe_but_typed.kind = NION_IDN_UNICODE;
    safe_but_typed.risk = NION_IDN_SAFE;
    safe_but_typed.ascii = (gchar *)"example.com";
    ok(nion_idn_banner_text(&safe_but_typed) == NULL,
       "SAFE risk: no banner even with a host set");
}

int
main(void)
{
    test_plain_hosts_stay_silent();
    test_encoded_imitation_is_named();
    test_unicode_imitation_is_named();
    test_legitimate_idn_is_stated_not_warned();
    test_encoded_harmless_name_decodes();
    test_degenerate_verdicts();

    g_printerr("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
