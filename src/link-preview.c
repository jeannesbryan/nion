/* Copyright (C) 2026 Jeannes Bryan */

#include "link-preview.h"

#include <string.h>

/* Control characters include newlines and tabs. A link attribute may contain
 * them, and a label that receives them would break the single bottom line or
 * make the address look like two entries. They become a space, not a deletion,
 * so "https://a\nb" does not silently read as "https://ab". */
gchar *nion_link_preview_text(const gchar *uri)
{
    if (!uri || !*uri)
        return NULL;

    gchar *valid = g_utf8_validate(uri, -1, NULL)
                       ? g_strdup(uri)
                       : g_utf8_make_valid(uri, -1);

    GString *out = g_string_sized_new(strlen(valid));
    for (const gchar *p = valid; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_iscntrl(c))
            g_string_append_c(out, ' ');
        else
            g_string_append_unichar(out, c);
    }
    g_free(valid);

    g_strstrip(out->str);
    out->len = strlen(out->str);
    if (out->len == 0) {
        g_string_free(out, TRUE);
        return NULL;
    }

    if (g_utf8_strlen(out->str, -1) > NION_LINK_PREVIEW_MAX_CHARS) {
        const gchar *cut =
            g_utf8_offset_to_pointer(out->str, NION_LINK_PREVIEW_MAX_CHARS - 1);
        g_string_truncate(out, (gsize)(cut - out->str));
        g_string_append(out, "\xe2\x80\xa6"); /* U+2026 HORIZONTAL ELLIPSIS */
    }
    return g_string_free(out, FALSE);
}
