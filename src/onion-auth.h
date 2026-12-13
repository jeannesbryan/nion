/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_ONION_AUTH_H
#define NION_ONION_AUTH_H

#include <glib.h>

/* v2.4.0 #8 — opening onion services that require a client key.
 *
 * Tor reads `ClientOnionAuthDir` once at start-up and looks for files matching
 * `*.auth_private`, each holding one line:
 *
 *     <56-char v3 address>.onion:descriptor:x25519:<base64 secret>
 *
 * Three rules, and each one is a way this could go wrong:
 *   1. A key is a private key. It is written only into a directory only the user
 *      can read (0700) as a file only the user can read (0600). If the directory
 *      cannot be brought to that state, the feature stays OFF: NiOn never hands
 *      Tor a path that other users can read.
 *   2. A file from outside is untrusted. Exactly one line, a real v3 address, and
 *      a secret that decodes to exactly 32 bytes. Anything else is refused with a
 *      reason, never written and then rejected by Tor at start-up.
 *   3. Tor reads the directory at start-up only, so the interface says "takes
 *      effect after NiOn restarts" rather than pretending otherwise.
 *
 * GTK-free so all of it can be tested without a display or a Tor process.
 */

#define NION_ONION_AUTH_SUFFIX ".auth_private"
#define NION_ONION_AUTH_ONION_LEN 62   /* 56 base32 characters + ".onion" */
#define NION_ONION_AUTH_SECRET_BYTES 32

/* Validates one line of an auth_private file. Returns TRUE and (optionally) the
 * hostname and decoded secret length when it is exactly right. */
gboolean nion_onion_auth_validate_line(const gchar *line, gchar **out_hostname,
                                       gsize *out_secret_len);

/* Normalises the content of an auth_private file to one line ending in "\n".
 * Refuses anything that is not exactly one valid entry, with a reason a dialog
 * can show. Returns NULL on refusal. */
gchar *nion_onion_auth_normalize(const gchar *content, GError **error);

/* Prepares dir for Tor: creates it when missing, and refuses to continue unless it
 * is a directory with no group/other permission bits. */
gboolean nion_onion_auth_dir_ready(const gchar *dir, GError **error);

/* Writes a validated key into dir as <hostname>.auth_private with mode 0600.
 * Returns the path written (caller frees) or NULL with error set. */
gchar *nion_onion_auth_write(const gchar *dir, const gchar *content, GError **error);

/* TRUE when dir may be passed to Tor as ClientOnionAuthDir: it is ready (above)
 * and holds at least one file that passes validation. A directory that exists but
 * holds nothing would only add an option Tor ignores. */
gboolean nion_onion_auth_usable(const gchar *dir);

/* Number of validated keys in dir, for the menu label. 0 when unusable. */
guint nion_onion_auth_count(const gchar *dir);

#endif /* NION_ONION_AUTH_H */
