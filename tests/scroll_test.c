/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #2 — scroll position memory: the decisions, without a browser.
 *
 * Links the real src/scroll.c. The WebKit plumbing (measuring, applying) is not
 * here; what is here is every rule that could otherwise make the feature lie:
 * an offset that belongs to another address, an absurd offset, and a page that
 * answers with something that is not a number.
 */

#include "scroll.h"

#include <glib.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failed = 0;

static void want_int(const char *label, gint got, gint want)
{
    checks++;
    if (got != want) {
        failed++;
        fprintf(stderr, "MELESET %s: got %d, want %d\n", label, got, want);
    }
}

static void ok(const char *label, gboolean condition)
{
    checks++;
    if (!condition) {
        failed++;
        fprintf(stderr, "MELESET %s\n", label);
    }
}

static void want_restore(const char *label, const char *saved_uri, const char *current_uri,
                         gint saved_y, gboolean want_ok, gint want_y)
{
    gint out = -1;
    gboolean got = nion_scroll_should_restore(saved_uri, current_uri, saved_y, &out);
    checks++;
    if (got != want_ok) {
        failed++;
        fprintf(stderr, "MELESET %s: restore %s, want %s\n", label,
                got ? "allowed" : "refused", want_ok ? "allowed" : "refused");
        return;
    }
    if (want_ok)
        want_int(label, out, want_y);
}

int main(void)
{
    /* ---- bounds ---- */
    want_int("clamp negative", nion_scroll_clamp(-1), 0);
    want_int("clamp very negative", nion_scroll_clamp(-100000), 0);
    want_int("clamp zero", nion_scroll_clamp(0), 0);
    want_int("clamp ordinary", nion_scroll_clamp(1234), 1234);
    want_int("clamp maximum", nion_scroll_clamp(NION_SCROLL_MAX_Y), NION_SCROLL_MAX_Y);
    want_int("clamp above maximum", nion_scroll_clamp(NION_SCROLL_MAX_Y + 1),
             NION_SCROLL_MAX_Y);
    want_int("clamp absurd", nion_scroll_clamp(2000000000), NION_SCROLL_MAX_Y);

    /* ---- the address rule ---- */
    const char *page = "https://example.com/article";
    want_restore("same address", page, page, 700, TRUE, 700);
    want_restore("different address", page, "https://example.com/other", 700, FALSE, 0);
    want_restore("redirected host", page, "https://www.example.com/article", 700, FALSE, 0);
    want_restore("scheme upgrade", "http://example.com/article", page, 700, FALSE, 0);
    want_restore("no saved address", NULL, page, 700, FALSE, 0);
    want_restore("no current address", page, NULL, 700, FALSE, 0);
    want_restore("empty saved address", "", page, 700, FALSE, 0);
    want_restore("empty current address", page, "", 700, FALSE, 0);
    want_restore("zero position", page, page, 0, FALSE, 0);
    want_restore("negative position", page, page, -5, FALSE, 0);
    want_restore("position above the bound is clamped", page, page,
                 NION_SCROLL_MAX_Y + 500, TRUE, NION_SCROLL_MAX_Y);

    /* A NULL out pointer must not crash: the caller may only want the answer. */
    checks++;
    if (!nion_scroll_should_restore(page, page, 100, NULL)) {
        failed++;
        fprintf(stderr, "MELESET should_restore refuses a NULL output\n");
    }

    /* ---- the script ---- */
    gchar *s1 = nion_scroll_restore_script(700);
    ok("script carries the position", s1 && strstr(s1, "const want=700;"));
    ok("script scrolls the window", s1 && strstr(s1, "window.scrollTo"));
    ok("script clamps against the document", s1 && strstr(s1, "Math.min(want,max)"));
    ok("script reports what it reached", s1 && strstr(s1, "String(Math.round(window.scrollY||0))"));
    /* Only a bounded integer may enter the script. */
    ok("script has no quotes", s1 && !strchr(s1, '\''));
    ok("script has no double quotes", s1 && !strchr(s1, '"'));
    g_free(s1);

    gchar *s2 = nion_scroll_restore_script(-40);
    ok("negative position becomes zero in the script", s2 && strstr(s2, "const want=0;"));
    g_free(s2);

    gchar *s3 = nion_scroll_restore_script(NION_SCROLL_MAX_Y * 10);
    gchar *expected = g_strdup_printf("const want=%d;", NION_SCROLL_MAX_Y);
    ok("absurd position is bounded in the script", s3 && strstr(s3, expected));
    g_free(expected);
    g_free(s3);

    const gchar *probe = nion_scroll_probe_script();
    ok("probe asks for the position", probe && strcmp(probe,
        "String(Math.round(window.scrollY||0))") == 0);

    /* ---- what the page answers ---- */
    want_int("parse plain", nion_scroll_parse_result("0"), 0);
    want_int("parse ordinary", nion_scroll_parse_result("1234"), 1234);
    want_int("parse padded", nion_scroll_parse_result("  42  "), 42);
    want_int("parse rounds", nion_scroll_parse_result("1234.6"), 1235);
    want_int("parse negative is zero", nion_scroll_parse_result("-5"), 0);
    want_int("parse above bound", nion_scroll_parse_result("99999999"), NION_SCROLL_MAX_Y);
    want_int("parse null", nion_scroll_parse_result("null"), -1);
    want_int("parse undefined", nion_scroll_parse_result("undefined"), -1);
    want_int("parse empty", nion_scroll_parse_result(""), -1);
    want_int("parse NULL", nion_scroll_parse_result(NULL), -1);
    want_int("parse letters", nion_scroll_parse_result("abc"), -1);
    want_int("parse unit suffix", nion_scroll_parse_result("12px"), -1);
    want_int("parse comma decimal", nion_scroll_parse_result("12,5"), -1);
    want_int("parse infinity", nion_scroll_parse_result("inf"), -1);
    want_int("parse NaN", nion_scroll_parse_result("NaN"), -1);
    want_int("parse exception text", nion_scroll_parse_result("TypeError: d is null"), -1);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
