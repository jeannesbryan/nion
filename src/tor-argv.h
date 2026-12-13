/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_TOR_ARGV_H
#define NION_TOR_ARGV_H

#include <glib.h>

/* v2.4.0 #8 — the Tor command line, in one testable place.
 *
 * The arguments were assembled inline at the g_subprocess_new() call, which made
 * the one rule this feature needs impossible to test: an option that must be
 * absent when the feature is off. Building the vector separately costs nothing and
 * turns "feature off ⇒ argument absent" into an assertion.
 *
 * onion_auth_dir is the directory to pass as ClientOnionAuthDir, or NULL when
 * client authorization is unused. Callers pass it only after
 * nion_onion_auth_usable() agreed; this function does not touch the filesystem.
 */

gchar **nion_tor_argv_build(const gchar *binary, const gchar *torrc_path,
                            const gchar *data_dir, const gchar *socks_endpoint,
                            const gchar *owner_pid, const gchar *onion_auth_dir);

#endif /* NION_TOR_ARGV_H */
