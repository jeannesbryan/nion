/* Copyright (C) 2026 Jeannes Bryan */

/* Behavioural tests for the hovered-link address (v2.4.1).
 *
 * The display string is not a navigation decision. What it must get right:
 *
 *   - an ordinary address is shown as it is, and nothing is shown when there is
 *     no address to show;
 *   - control characters cannot break the single bottom line;
 *   - a hostile or very long link attribute cannot flood the label, and a cut
 *     never lands inside a UTF-8 character;
 *   - the scheme is not rewritten: the bar shows what a click would try to open,
 *     and NiOn's own rules still decide whether it may.
 */

#include <glib.h>
#include <string.h>

#include "link-preview.h"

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

static gboolean
all_clean_text(const gchar *text)
{
    if (!text || !g_utf8_validate(text, -1, NULL))
        return FALSE;
    for (const gchar *p = text; *p; p = g_utf8_next_char(p)) {
        if (g_unichar_iscntrl(g_utf8_get_char(p)))
            return FALSE;
    }
    return TRUE;
}

static void
test_empty_inputs(void)
{
    gchar *out = nion_link_preview_text(NULL);
    ok(out == NULL, "NULL input shows nothing");
    g_free(out);

    out = nion_link_preview_text("");
    ok(out == NULL, "empty input shows nothing");
    g_free(out);

    out = nion_link_preview_text("  \t\n ");
    ok(out == NULL, "whitespace and control characters alone show nothing");
    g_free(out);
}

static void
test_ordinary_address(void)
{
    gchar *out = nion_link_preview_text("https://example.com/a?b=1#c");
    ok(out && g_strcmp0(out, "https://example.com/a?b=1#c") == 0,
       "an ordinary address is shown unchanged");
    ok(all_clean_text(out), "an ordinary address stays clean text");
    g_free(out);

    out = nion_link_preview_text("  https://example.com/  ");
    ok(out && g_strcmp0(out, "https://example.com/") == 0,
       "surrounding whitespace is trimmed");
    g_free(out);
}

static void
test_control_characters(void)
{
    gchar *out = nion_link_preview_text("https://example.com/a\nb\tc");
    ok(out && g_strcmp0(out, "https://example.com/a b c") == 0,
       "newline and tab become spaces instead of vanishing");
    ok(all_clean_text(out), "newline and tab do not survive into the label");
    g_free(out);

    out = nion_link_preview_text("https://example.com/a\x7f" "b");
    ok(out && g_strcmp0(out, "https://example.com/a b") == 0,
       "DEL becomes a space");
    g_free(out);

    /* U+0085 NEXT LINE is a two-byte UTF-8 control character. */
    out = nion_link_preview_text("https://example.com/a\xc2\x85" "b");
    ok(out && g_strcmp0(out, "https://example.com/a b") == 0,
       "a C1 control character becomes a space");
    ok(all_clean_text(out), "a C1 control character does not survive");
    g_free(out);
}

static void
test_invalid_utf8(void)
{
    gchar *out = nion_link_preview_text("https://ex\xff" "ample.com/");
    ok(out != NULL, "an address with an invalid byte is still shown");
    ok(out && g_utf8_validate(out, -1, NULL), "the displayed text is valid UTF-8");
    ok(all_clean_text(out), "the displayed text has no control characters");
    g_free(out);
}

static void
test_length_bound(void)
{
    /* Exactly the bound is shown in full; one character more is cut. */
    gchar *fits = g_strnfill(NION_LINK_PREVIEW_MAX_CHARS, 'a');
    gchar *out = nion_link_preview_text(fits);
    ok(out && g_strcmp0(out, fits) == 0, "text at the bound is not truncated");
    g_free(out);
    g_free(fits);

    gchar *one_over = g_strnfill(NION_LINK_PREVIEW_MAX_CHARS + 1, 'b');
    out = nion_link_preview_text(one_over);
    ok(out && g_utf8_strlen(out, -1) == NION_LINK_PREVIEW_MAX_CHARS,
       "text over the bound is cut to the bound");
    ok(out && g_str_has_suffix(out, "\xe2\x80\xa6"),
       "a truncated address ends in an ellipsis");
    g_free(out);
    g_free(one_over);

    /* A multibyte address is cut on a character boundary, not a byte boundary. */
    GString *wide = g_string_new("https://example.com/");
    for (gint i = 0; i < NION_LINK_PREVIEW_MAX_CHARS * 2; i++)
        g_string_append(wide, "\xc3\xa9"); /* U+00E9 */
    out = nion_link_preview_text(wide->str);
    ok(out && g_utf8_validate(out, -1, NULL),
       "a truncated multibyte address is still valid UTF-8");
    ok(out && g_utf8_strlen(out, -1) == NION_LINK_PREVIEW_MAX_CHARS,
       "a truncated multibyte address has exactly the bound in characters");
    ok(out && g_str_has_suffix(out, "\xe2\x80\xa6"),
       "a truncated multibyte address ends in an ellipsis");
    g_free(out);
    g_string_free(wide, TRUE);
}

static void
test_scheme_is_not_rewritten(void)
{
    static const gchar *addresses[] = {
        "javascript:alert(1)",
        "mailto:someone@example.com",
        "magnet:?xt=urn:btih:0123456789",
    };
    for (guint i = 0; i < G_N_ELEMENTS(addresses); i++) {
        gchar *out = nion_link_preview_text(addresses[i]);
        ok(out && g_strcmp0(out, addresses[i]) == 0,
           "the displayed address is the link's own address, not a rewrite");
        g_free(out);
    }
}

int
main(void)
{
    test_empty_inputs();
    test_ordinary_address();
    test_control_characters();
    test_invalid_utf8();
    test_length_bound();
    test_scheme_is_not_rewritten();

    g_printerr("%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
