/* Copyright (C) 2026 Jeannes Bryan */

/* v2.4.0 #8 — the Tor argument vector. Pure: no process, no filesystem. */

#include "tor-argv.h"

gchar **nion_tor_argv_build(const gchar *binary, const gchar *torrc_path,
                            const gchar *data_dir, const gchar *socks_endpoint,
                            const gchar *owner_pid, const gchar *onion_auth_dir)
{
    GPtrArray *args = g_ptr_array_new();

    /* The program name comes first and is never optional: a NULL binary would
     * silently turn the first option into the program. */
    g_ptr_array_add(args, g_strdup(binary ? binary : ""));
    g_ptr_array_add(args, g_strdup("-f"));
    g_ptr_array_add(args, g_strdup(torrc_path ? torrc_path : ""));
    g_ptr_array_add(args, g_strdup("--DataDirectory"));
    g_ptr_array_add(args, g_strdup(data_dir ? data_dir : ""));
    g_ptr_array_add(args, g_strdup("--SocksPort"));
    g_ptr_array_add(args, g_strdup(socks_endpoint ? socks_endpoint : ""));
    g_ptr_array_add(args, g_strdup("--__OwningControllerProcess"));
    g_ptr_array_add(args, g_strdup(owner_pid ? owner_pid : ""));

    /* Present only when there is a private directory with at least one usable key.
     * An empty option would make Tor start and then fail to read the key, which is
     * a worse experience than not offering the feature at all. */
    if (onion_auth_dir && *onion_auth_dir) {
        g_ptr_array_add(args, g_strdup("--ClientOnionAuthDir"));
        g_ptr_array_add(args, g_strdup(onion_auth_dir));
    }

    g_ptr_array_add(args, g_strdup("--Log"));
    g_ptr_array_add(args, g_strdup("notice stdout"));
    g_ptr_array_add(args, NULL);

    return (gchar **)g_ptr_array_free(args, FALSE);
}
