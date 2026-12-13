/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #8 — onion client authorization: validation, the private directory, and
 * the one-line file Tor expects. No GTK, no tor process. */

#include "onion-auth.h"

#include <glib/gstdio.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* v3 onion addresses are 56 base32 characters (a-z, 2-7) plus ".onion". */
static gboolean nion_onion_auth_hostname_is_v3(const gchar *host)
{
    if (!host || strlen(host) != NION_ONION_AUTH_ONION_LEN)
        return FALSE;
    if (!g_str_has_suffix(host, ".onion"))
        return FALSE;

    for (gsize i = 0; i < NION_ONION_AUTH_ONION_LEN - 6; i++) {
        gchar c = host[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7')))
            return FALSE;
    }
    return TRUE;
}

gboolean nion_onion_auth_validate_line(const gchar *line, gchar **out_hostname,
                                       gsize *out_secret_len)
{
    if (out_hostname)
        *out_hostname = NULL;
    if (out_secret_len)
        *out_secret_len = 0;
    if (!line)
        return FALSE;

    /* Trim once, here: Tor tolerates a trailing newline but not stray spaces. */
    gchar *trimmed = g_strdup(line);
    g_strstrip(trimmed);

    gboolean valid = FALSE;
    gchar **parts = g_strsplit(trimmed, ":", 4);
    if (parts && g_strv_length(parts) == 4) {
        const gchar *host = parts[0];
        const gchar *type = parts[1];
        const gchar *key_type = parts[2];
        const gchar *secret = parts[3];

        if (nion_onion_auth_hostname_is_v3(host) &&
            g_strcmp0(type, "descriptor") == 0 &&
            g_strcmp0(key_type, "x25519") == 0 &&
            secret && *secret) {
            /* The secret must decode to exactly 32 bytes. A short or long key is
             * refused here rather than turned into a start-up failure. */
            gsize decoded_len = 0;
            guchar *decoded = g_base64_decode(secret, &decoded_len);
            valid = decoded != NULL && decoded_len == NION_ONION_AUTH_SECRET_BYTES;
            if (decoded)
                g_free(decoded);
            if (valid) {
                if (out_hostname)
                    *out_hostname = g_strdup(host);
                if (out_secret_len)
                    *out_secret_len = decoded_len;
            }
        }
    }
    g_strfreev(parts);
    g_free(trimmed);
    return valid;
}

gchar *nion_onion_auth_normalize(const gchar *content, GError **error)
{
    if (error)
        *error = NULL;
    if (!content || !*content) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The file is empty.");
        return NULL;
    }

    /* Split into lines and ignore empty ones — a trailing newline is normal — but
     * refuse a second entry: one file is one key, and silently keeping the first
     * line of a multi-key file would drop keys without saying so. */
    gchar **lines = g_strsplit(content, "\n", -1);
    gchar *only = NULL;
    guint found = 0;
    for (guint i = 0; lines && lines[i]; i++) {
        gchar *line = lines[i];
        g_strstrip(line);
        if (!*line)
            continue;
        found++;
        if (found > 1) {
            g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                                "The file holds more than one key. Import one key at a time.");
            g_strfreev(lines);
            g_free(only);
            return NULL;
        }
        only = g_strdup(line);
    }
    g_strfreev(lines);

    if (!only) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The file holds no key.");
        return NULL;
    }

    gchar *hostname = NULL;
    gsize secret_len = 0;
    if (!nion_onion_auth_validate_line(only, &hostname, &secret_len)) {
        g_free(only);
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "This is not a valid onion client key: expected "
                            "<56-character address>.onion:descriptor:x25519:<32-byte base64 secret>.");
        return NULL;
    }
    g_free(hostname);

    /* One canonical line, one newline. Tor is strict about the format, so what is
     * written is what was validated, not the user's spacing. */
    gchar *normalized = g_strconcat(only, "\n", NULL);
    g_free(only);
    return normalized;
}

gboolean nion_onion_auth_dir_ready(const gchar *dir, GError **error)
{
    if (error)
        *error = NULL;
    if (!dir || !*dir) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "There is nowhere to keep onion client keys.");
        return FALSE;
    }

    if (!g_file_test(dir, G_FILE_TEST_EXISTS)) {
        if (g_mkdir_with_parents(dir, 0700) != 0) {
            g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                                "The onion client key directory could not be created.");
            return FALSE;
        }
    }

    struct stat st;
    if (g_stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "The onion client key path is not a directory.");
        return FALSE;
    }

    /* A key directory another user can read is not a key directory. NiOn refuses to
     * pass it to Tor rather than trusting the permission bits to be fixed later. */
    if ((st.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_PERM,
                            "The onion client key directory is readable by other users. "
                            "NiOn will not use it until it is private (mode 0700).");
        return FALSE;
    }
    return TRUE;
}

gchar *nion_onion_auth_write(const gchar *dir, const gchar *content, GError **error)
{
    if (error)
        *error = NULL;

    gchar *normalized = nion_onion_auth_normalize(content, error);
    if (!normalized)
        return NULL;

    gchar *hostname = NULL;
    if (!nion_onion_auth_validate_line(normalized, &hostname, NULL)) {
        g_free(normalized);
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                            "The key could not be validated.");
        return NULL;
    }

    if (!nion_onion_auth_dir_ready(dir, error)) {
        g_free(hostname);
        g_free(normalized);
        return NULL;
    }

    gchar *filename = g_strconcat(hostname, NION_ONION_AUTH_SUFFIX, NULL);
    gchar *path = g_build_filename(dir, filename, NULL);
    g_free(filename);
    g_free(hostname);

    /* 0600 from the moment it exists: g_file_set_contents would create it with the
     * process umask and leave a window where another user could read a key. */
    gint fd = g_open(path, O_CREAT | O_WRONLY | O_TRUNC, 0600);
    if (fd < 0) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "The key file could not be created.");
        g_free(path);
        g_free(normalized);
        return NULL;
    }
    /* Explicit chmod as well: an existing file keeps its mode through O_TRUNC. */
    g_chmod(path, 0600);
    gsize len = strlen(normalized);
    gssize written = write(fd, normalized, len);
    close(fd);
    g_free(normalized);

    if (written != (gssize)len) {
        g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_FAILED,
                            "The key file could not be written completely.");
        g_free(path);
        return NULL;
    }
    return path;
}

guint nion_onion_auth_count(const gchar *dir)
{
    if (!dir || !*dir || !g_file_test(dir, G_FILE_TEST_IS_DIR))
        return 0;

    GError *error = NULL;
    if (!nion_onion_auth_dir_ready(dir, &error)) {
        g_clear_error(&error);
        return 0;
    }

    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d)
        return 0;

    guint count = 0;
    const gchar *name = NULL;
    while ((name = g_dir_read_name(d))) {
        if (!g_str_has_suffix(name, NION_ONION_AUTH_SUFFIX))
            continue;
        gchar *path = g_build_filename(dir, name, NULL);
        gchar *content = NULL;
        if (g_file_get_contents(path, &content, NULL, NULL)) {
            gchar *normalized = nion_onion_auth_normalize(content, NULL);
            if (normalized)
                count++;
            g_free(normalized);
        }
        g_free(content);
        g_free(path);
    }
    g_dir_close(d);
    return count;
}

gboolean nion_onion_auth_usable(const gchar *dir)
{
    return nion_onion_auth_count(dir) > 0;
}
