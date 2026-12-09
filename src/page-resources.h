/* Copyright (C) 2026 Jeannes Bryan */

#ifndef NION_PAGE_RESOURCES_H
#define NION_PAGE_RESOURCES_H

#include <glib.h>

/* Per-page resource report (v2.3.14, feature 2).
 *
 * What this measures: the hosts WebKit actually asked for while loading the
 * page, and how many requests each received. It is built from the
 * WebKitWebView::resource-load-started signal.
 *
 * What it deliberately does NOT claim, because the measurement cannot support
 * it:
 *   - bytes or transfer size. The signal fires before any response exists, so
 *     there is nothing to weigh at that moment.
 *   - content type. Same reason: no response yet.
 *   - how many requests were blocked. A blocked request never reaches this
 *     signal, so its absence is not observable here either.
 *   - requests embedded as data: or blob: URLs. They have no host and never
 *     touch the network, so counting them would inflate a number that is
 *     supposed to describe network hosts.
 *
 * The ordering problem this design solves: the host of the page is not reliably
 * known when the first request arrives (at LOAD_STARTED the view can still
 * report the previous address). Classification is therefore computed when the
 * numbers are read, against whatever page host is known by then, instead of
 * being frozen at the moment a request arrives.
 */

typedef struct _NionPageResources NionPageResources;

NionPageResources *nion_page_resources_new(void);
void nion_page_resources_free(NionPageResources *resources);

/* Forget the previous page and remember the host of this one. Pass NULL when
 * the address is not known yet; the tables are still cleared. */
void nion_page_resources_reset(NionPageResources *resources, const gchar *page_uri);

/* Name the page whose requests are being counted, without discarding what has
 * already been counted. This exists because the address at LOAD_STARTED can
 * still be the previous page's: the counts begin there, and the page host
 * becomes trustworthy at LOAD_COMMITTED. */
void nion_page_resources_set_page_uri(NionPageResources *resources, const gchar *page_uri);

/* Record one request WebKit issued. Requests with no host (data:, blob:,
 * about:) are ignored on purpose, not counted as "somewhere". */
void nion_page_resources_note_request(NionPageResources *resources, const gchar *uri);

guint nion_page_resources_total(const NionPageResources *resources);
guint nion_page_resources_first_party(const NionPageResources *resources);
/* Requests that went somewhere other than the page's own host. Zero when the
 * page host is not known yet, because "other" is a comparison and there is
 * nothing to compare against: reporting all of them as third-party would be a
 * claim the measurement cannot support. */
guint nion_page_resources_third_party(const NionPageResources *resources);
guint nion_page_resources_host_count(const NionPageResources *resources);

/* One line for the panel. Returns "Not measured yet." rather than "0" when
 * nothing has been observed, because a zero would read as "this page asked for
 * nothing" and that has not been established. It returns the same sentence when
 * requests were seen but no page was named (page_host still NULL), because those
 * counts belong to a navigation that has not committed — and may never: measured
 * 2026-12-09, a load that dies at the proxy delivers LOAD_FINISHED with an empty
 * address and no LOAD_COMMITTED at all. A number there would describe a page
 * that does not exist. */
gchar *nion_page_resources_summary(const NionPageResources *resources);

/* The other hosts, for the detail line, or NULL when every request went to the
 * page's own host — and NULL when there is no page host yet, for the same reason
 * as the summary. Capped, with the remainder stated as a number. */
gchar *nion_page_resources_other_hosts(const NionPageResources *resources);

#endif /* NION_PAGE_RESOURCES_H */
