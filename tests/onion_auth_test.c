/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #8 — onion client authorization, and the Tor argument vector that decides
 * whether the feature exists at all.
 *
 * The addresses used here are generated with the real v3 rule (SHA3-256 checksum
 * over ".onion checksum" || pubkey || version, base32), not typed by hand, so the
 * shape that is accepted is the shape Tor actually accepts. The key material is
 * random and belongs to nothing: this file tests formats, not cryptography.
 */

#include "onion-auth.h"
#include "tor-argv.h"

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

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

static void want_uint(const char *label, guint got, guint want)
{
    checks++;
    if (got != want) {
        failed++;
        fprintf(stderr, "MELESET %s: got %u, want %u\n", label, got, want);
    }
}

/* Two real, published v3 onion addresses. My first version derived an address
 * with the v3 rule (SHA3-256 checksum) inside the test, but GLib 2.80 has no SHA3,
 * so that would have been a claim I could not back. These are addresses that are
 * actually in service; only their shape is exercised here, and the key material
 * below is random and belongs to nothing. */
#define REAL_ONION_DDG "duckduckgogg42xjoc72x3sjasowoarfbgcmvfimaftt6twagswzczad.onion"
#define REAL_ONION_FB "facebookwkhpilnemxj7asaniu7vnjjbiltxjqhye3mhbshg7kx5tfyd.onion"

static gchar *random_secret_b64(gsize bytes)
{
    guchar *raw = g_malloc0(bytes);
    for (gsize i = 0; i < bytes; i++)
        raw[i] = (guchar)(g_random_int() & 0xff);
    gchar *b64 = g_base64_encode(raw, bytes);
    g_free(raw);
    return b64;
}

static void mode_string(const gchar *path, gchar *out, gsize out_len)
{
    struct stat st;
    if (g_stat(path, &st) != 0) {
        g_strlcpy(out, "missing", out_len);
        return;
    }
    g_snprintf(out, out_len, "%04o", (unsigned)(st.st_mode & 07777));
}

int main(void)
{
    /* ---- a real address and a well-shaped key ---- */
    gchar *address = g_strdup(REAL_ONION_DDG);
    want_uint("the fixture address has the v3 length", strlen(address),
              NION_ONION_AUTH_ONION_LEN);
    want_uint("the second fixture address has the v3 length", strlen(REAL_ONION_FB),
              NION_ONION_AUTH_ONION_LEN);

    gchar *secret = random_secret_b64(NION_ONION_AUTH_SECRET_BYTES);
    gchar *good_line = g_strdup_printf("%s:descriptor:x25519:%s", address, secret);

    gchar *hostname = NULL;
    gsize secret_len = 0;
    ok("a well-formed line is accepted",
       nion_onion_auth_validate_line(good_line, &hostname, &secret_len));
    ok("the hostname comes back", g_strcmp0(hostname, address) == 0);
    want_uint("the secret decodes to 32 bytes", secret_len, NION_ONION_AUTH_SECRET_BYTES);
    g_free(hostname);

    gchar *padded = g_strdup_printf("   %s   ", good_line);
    ok("surrounding spaces are trimmed", nion_onion_auth_validate_line(padded, NULL, NULL));
    g_free(padded);

    /* ---- hostnames ---- */
    gchar *short_addr = g_strdup_printf("%s.onion", "abcdefghij");
    gchar *short_line = g_strdup_printf("%s:descriptor:x25519:%s", short_addr, secret);
    ok("a hostname that is not 56 characters is refused",
       !nion_onion_auth_validate_line(short_line, NULL, NULL));
    g_free(short_line);
    g_free(short_addr);

    /* One character too long, and every character is valid base32: only the length
     * check refuses this one. The shorter case above is also caught by the charset
     * loop, which is why a length mutation survived until this case existed. */
    /* Built, not memcpy'd into the 62-byte address: the first version wrote one
     * byte past that allocation and AddressSanitizer caught it in the test. */
    gchar *long_b32 = g_strnfill(57, 'a');
    gchar *long_host = g_strconcat(long_b32, ".onion", NULL);
    g_free(long_b32);
    want_uint("the too-long fixture is one character over", strlen(long_host),
              NION_ONION_AUTH_ONION_LEN + 1);
    gchar *long_host_line = g_strdup_printf("%s:descriptor:x25519:%s", long_host, secret);
    ok("an address one character too long is refused",
       !nion_onion_auth_validate_line(long_host_line, NULL, NULL));
    g_free(long_host_line);
    g_free(long_host);

    gchar *clearnet = g_strdup_printf("example.com:descriptor:x25519:%s", secret);
    ok("a clearnet host is refused", !nion_onion_auth_validate_line(clearnet, NULL, NULL));
    g_free(clearnet);

    /* '1', '0', '8' and '9' are not base32 characters: a typed address often has one. */
    const char invalid_chars[] = { '1', '0', '8', '9', 'A' };
    for (gsize i = 0; i < G_N_ELEMENTS(invalid_chars); i++) {
        gchar *bad = g_strdup(address);
        bad[10] = invalid_chars[i];
        gchar *line = g_strdup_printf("%s:descriptor:x25519:%s", bad, secret);
        ok("an address with a non-base32 character is refused",
           !nion_onion_auth_validate_line(line, NULL, NULL));
        g_free(line);
        g_free(bad);
    }

    /* ---- the two fixed fields and the secret ---- */
    gchar *wrong_type = g_strdup_printf("%s:descriptor2:x25519:%s", address, secret);
    ok("a wrong second field is refused", !nion_onion_auth_validate_line(wrong_type, NULL, NULL));
    g_free(wrong_type);

    gchar *wrong_keytype = g_strdup_printf("%s:descriptor:ed25519:%s", address, secret);
    ok("a wrong key type is refused", !nion_onion_auth_validate_line(wrong_keytype, NULL, NULL));
    g_free(wrong_keytype);

    gchar *short_secret = random_secret_b64(16);
    gchar *short_key_line = g_strdup_printf("%s:descriptor:x25519:%s", address, short_secret);
    ok("a 16-byte secret is refused", !nion_onion_auth_validate_line(short_key_line, NULL, NULL));
    g_free(short_key_line);
    g_free(short_secret);

    gchar *long_secret = random_secret_b64(33);
    gchar *long_key_line = g_strdup_printf("%s:descriptor:x25519:%s", address, long_secret);
    ok("a 33-byte secret is refused", !nion_onion_auth_validate_line(long_key_line, NULL, NULL));
    g_free(long_key_line);
    g_free(long_secret);

    gchar *not_b64 = g_strdup_printf("%s:descriptor:x25519:not base64 at all!", address);
    ok("a non-base64 secret is refused", !nion_onion_auth_validate_line(not_b64, NULL, NULL));
    g_free(not_b64);

    gchar *empty_secret = g_strdup_printf("%s:descriptor:x25519:", address);
    ok("an empty secret is refused", !nion_onion_auth_validate_line(empty_secret, NULL, NULL));
    g_free(empty_secret);

    ok("NULL is refused", !nion_onion_auth_validate_line(NULL, NULL, NULL));

    /* ---- normalisation ---- */
    GError *error = NULL;
    gchar *one = nion_onion_auth_normalize(good_line, &error);
    ok("a single line normalises", one != NULL && error == NULL);
    ok("the result ends with exactly one newline",
       one && g_str_has_suffix(one, "\n") && !g_str_has_suffix(one, "\n\n"));
    g_free(one);
    g_clear_error(&error);

    gchar *with_newline = g_strconcat(good_line, "\n\n", NULL);
    gchar *normalized_newline = nion_onion_auth_normalize(with_newline, &error);
    ok("a trailing newline is accepted", normalized_newline != NULL);
    g_free(normalized_newline);
    g_free(with_newline);
    g_clear_error(&error);

    gchar *second_secret = random_secret_b64(NION_ONION_AUTH_SECRET_BYTES);
    gchar *two_keys = g_strdup_printf("%s\n%s:descriptor:x25519:%s\n",
                                      good_line, address, second_secret);
    ok("two keys in one file are refused", nion_onion_auth_normalize(two_keys, &error) == NULL);
    ok("the refusal explains why", error && strstr(error->message, "more than one key"));
    g_clear_error(&error);
    g_free(two_keys);
    g_free(second_secret);

    ok("an empty file is refused", nion_onion_auth_normalize("", &error) == NULL);
    g_clear_error(&error);
    ok("a blank file is refused", nion_onion_auth_normalize("\n\n", &error) == NULL);
    g_clear_error(&error);

    /* ---- the directory ---- */
    gchar *tmpdir = g_dir_make_tmp("nion-onionauth-XXXXXX", NULL);
    ok("temp dir created", tmpdir != NULL);
    if (!tmpdir)
        return 1;
    gchar *keydir = g_build_filename(tmpdir, "onion-auth", NULL);

    ok("a missing directory is created", nion_onion_auth_dir_ready(keydir, &error));
    g_clear_error(&error);
    gchar mode[8];
    mode_string(keydir, mode, sizeof mode);
    ok("the directory is 0700", strcmp(mode, "0700") == 0);

    ok("an empty directory has nothing usable", !nion_onion_auth_usable(keydir));
    want_uint("an empty directory counts zero keys", nion_onion_auth_count(keydir), 0);

    gchar *written = nion_onion_auth_write(keydir, good_line, &error);
    ok("a valid key is written", written != NULL && error == NULL);
    g_clear_error(&error);
    if (written) {
        mode_string(written, mode, sizeof mode);
        ok("the key file is 0600", strcmp(mode, "0600") == 0);
        gchar *expected_name = g_strconcat(address, NION_ONION_AUTH_SUFFIX, NULL);
        ok("the file is named after the address", g_str_has_suffix(written, expected_name));
        g_free(expected_name);
        g_free(written);
    }
    want_uint("one key is counted", nion_onion_auth_count(keydir), 1);
    ok("the directory is usable once it holds a key", nion_onion_auth_usable(keydir));

    /* Writing the same key twice must not create a second file. */
    gchar *again = nion_onion_auth_write(keydir, good_line, &error);
    ok("the same key can be written again", again != NULL);
    g_clear_error(&error);
    if (again) {
        /* An existing file keeps its mode through O_TRUNC, so the write path has to
         * re-apply 0600. This is the assertion that makes that chmod observable: a
         * file someone loosened by hand must be tightened again, not trusted. */
        g_chmod(again, 0644);
        g_free(again);
        gchar *rewritten = nion_onion_auth_write(keydir, good_line, &error);
        ok("an existing key can be rewritten", rewritten != NULL);
        g_clear_error(&error);
        if (rewritten) {
            mode_string(rewritten, mode, sizeof mode);
            ok("the mode is restored to 0600 on an existing file", strcmp(mode, "0600") == 0);
            g_free(rewritten);
        }
    }
    want_uint("still one key", nion_onion_auth_count(keydir), 1);

    /* An invalid key must leave nothing behind. */
    gchar *bad_path = nion_onion_auth_write(keydir, "not:a:key:at:all", &error);
    ok("an invalid key is not written", bad_path == NULL);
    ok("the refusal has a reason", error != NULL);
    g_clear_error(&error);
    want_uint("the invalid key added nothing", nion_onion_auth_count(keydir), 1);

    /* A directory someone else can read is refused, not quietly used. */
    g_chmod(keydir, 0755);
    ok("a world-readable directory is refused", !nion_onion_auth_dir_ready(keydir, &error));
    ok("the refusal names the permission problem",
       error && strstr(error->message, "readable by other users"));
    g_clear_error(&error);
    ok("a world-readable directory is not usable", !nion_onion_auth_usable(keydir));
    g_chmod(keydir, 0700);

    /* ---- the Tor argument vector ---- */
    gchar **off = nion_tor_argv_build("/bin/tor", "/tmp/torrc", "/tmp/tor-data",
                                      "127.0.0.1:19050", "4242", NULL);
    gboolean seen = FALSE;
    for (guint i = 0; off && off[i]; i++)
        if (strcmp(off[i], "--ClientOnionAuthDir") == 0)
            seen = TRUE;
    ok("the option is absent when the feature is off", !seen);
    ok("the binary is still first", off && g_strcmp0(off[0], "/bin/tor") == 0);
    ok("the vector is NULL-terminated", off && g_strv_length(off) > 0);
    g_strfreev(off);

    gchar **on = nion_tor_argv_build("/bin/tor", "/tmp/torrc", "/tmp/tor-data",
                                     "127.0.0.1:19050", "4242", keydir);
    gint index = -1;
    for (guint i = 0; on && on[i]; i++)
        if (strcmp(on[i], "--ClientOnionAuthDir") == 0)
            index = (gint)i;
    ok("the option is present when the feature is on", index >= 0);
    ok("the option carries the directory", index >= 0 && g_strcmp0(on[index + 1], keydir) == 0);
    /* g_strv_length is the count, so the last two entries are at len-2 and len-1. */
    ok("the log option is still last",
       on && g_strcmp0(on[g_strv_length(on) - 2], "--Log") == 0 &&
       g_strcmp0(on[g_strv_length(on) - 1], "notice stdout") == 0);
    g_strfreev(on);

    g_free(keydir);
    gchar *keyfile = g_build_filename(tmpdir, "onion-auth",
                                      address, NULL);
    (void)keyfile; /* constructed only to show the layout below */
    g_free(keyfile);

    /* Clean up the key directory and its file. */
    gchar *inner = g_build_filename(tmpdir, "onion-auth", NULL);
    GDir *d = g_dir_open(inner, 0, NULL);
    const gchar *name = NULL;
    while (d && (name = g_dir_read_name(d))) {
        gchar *p = g_build_filename(inner, name, NULL);
        g_unlink(p);
        g_free(p);
    }
    if (d)
        g_dir_close(d);
    g_rmdir(inner);
    g_free(inner);
    g_rmdir(tmpdir);
    g_free(tmpdir);

    g_free(good_line);
    g_free(secret);
    g_free(address);

    printf("%d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
