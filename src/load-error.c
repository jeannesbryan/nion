/* Copyright (C) 2026 Jeannes Bryan */

#include "load-error.h"

#include <gio/gio.h>
#include <webkit/webkit.h>

gboolean nion_load_error_is_navigation_interruption(const GError *error)
{
    if (!error)
        return FALSE;

    if (error->domain == WEBKIT_NETWORK_ERROR &&
        error->code == WEBKIT_NETWORK_ERROR_CANCELLED)
        return TRUE;

    if (error->domain == WEBKIT_POLICY_ERROR &&
        error->code == WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE)
        return TRUE;

    /* The network stack cancelled the load itself. WebKitGTK does not always
     * wrap this in its own domain: on a cold Tor circuit to a v3 onion service
     * the main resource failed with g-io-error-quark/19 and the message
     * "Operation was cancelled" (measured 2026-12-02, 1 of 3 attempts; the same
     * service answered in 7 s through the same Tor, so the page failure wording
     * "Onion service unavailable" was a false statement). Telling a cancellation
     * apart from a verdict about the service is the whole point of this
     * function, and the domain is an implementation detail. */
    if (error->domain == G_IO_ERROR && error->code == G_IO_ERROR_CANCELLED)
        return TRUE;

    return FALSE;
}
