/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 Jeannes Bryan */

#include <glib.h>

#include "idn-banner.h"

/* The visible sentence for an international or imitating address (v2.3.14).
 *
 * Everything said here comes from the verdict: no lookup, no blocklist, no
 * network. That is the same limit idn-guard.c works under, and it is why the
 * text describes what the name resolves to instead of judging the site.
 */

/* The two forms of the name, each only if it is usable and only if it says
 * something the other one does not. */
static void
pick_forms(const NionIdnVerdict *verdict, const gchar **ascii,
           const gchar **unicode)
{
    *ascii = NULL;
    *unicode = NULL;

    if (verdict->ascii && *verdict->ascii)
        *ascii = verdict->ascii;
    if (verdict->unicode && *verdict->unicode)
        *unicode = verdict->unicode;

    /* When decoding changed nothing, the second form is the same text twice and
     * printing both reads as a mistake. */
    if (*ascii && *unicode && g_strcmp0(*ascii, *unicode) == 0)
        *unicode = NULL;
}

const gchar *
nion_idn_banner_style(const NionIdnVerdict *verdict)
{
    if (!verdict || verdict->risk == NION_IDN_SAFE)
        return NULL;
    return verdict->risk == NION_IDN_SUSPICIOUS ? "suspicious" : "info";
}

gchar *
nion_idn_banner_text(const NionIdnVerdict *verdict)
{
    if (!verdict || verdict->risk == NION_IDN_SAFE)
        return NULL;

    const gchar *ascii = NULL;
    const gchar *unicode = NULL;
    pick_forms(verdict, &ascii, &unicode);

    /* A verdict with no name to show cannot be explained; staying silent beats
     * showing a sentence with a hole in it. */
    if (!ascii && !unicode)
        return NULL;

    const gchar *scripts = (verdict->scripts && *verdict->scripts)
                               ? verdict->scripts
                               : "characters from another script";

    if (verdict->risk == NION_IDN_SUSPICIOUS) {
        /* The encoded form is the dangerous one to hide: the address bar of an
         * imitating page reads "xn--pple-43d.com", which nobody can check by
         * eye. So when a decoded form exists, it leads. */
        if (unicode && ascii) {
            return g_strdup_printf(
                "This name is not what it looks like: %s is written with %s in "
                "one label, and it resolves to %s.",
                unicode, scripts, ascii);
        }
        return g_strdup_printf(
            "This name is not what it looks like: it is written with %s in one "
            "label, and it resolves to %s.",
            scripts, ascii ? ascii : unicode);
    }

    /* An international name with no sign of an imitation. Still worth a line,
     * because the ASCII form in the address bar is not what most people can
     * read, and reading the name is the whole point. */
    if (verdict->kind == NION_IDN_ENCODED && unicode && ascii) {
        return g_strdup_printf("Encoded international name. %s resolves to %s.",
                               unicode, ascii);
    }
    if (ascii && unicode) {
        return g_strdup_printf("International name. %s resolves to %s.", unicode,
                               ascii);
    }
    if (ascii) {
        return g_strdup_printf("International name. It resolves to %s.", ascii);
    }
    return g_strdup_printf("International name. It is written as %s.", unicode);
}
