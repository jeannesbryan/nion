#ifndef NION_MEMORY_REPORT_H
#define NION_MEMORY_REPORT_H

#include <glib.h>

/* Memory reporting for the start page (v2.3.11).
 *
 * NiOn tunes WebKit for a 4 GB machine and suspends background tabs, but until
 * now the user could not see the effect and could not ask for it early. This
 * module supplies both halves: a real measurement, and the wording that says
 * what was measured.
 *
 * Two rules from the privacy dashboard apply here unchanged:
 *   1. A number is only shown when it was read. If /proc cannot be read, the
 *      page says so instead of showing a plausible figure.
 *   2. The measurement is described for what it is. Resident memory of the
 *      process tree is not "free RAM", and this module never calls it that.
 *
 * GTK-free on purpose: RSS parsing is the part that can be wrong, and a fixture
 * directory lets the parser be exercised without a live browser.
 */

/* Sum of VmRSS over the process tree rooted at root_pid, in bytes.
 *
 * proc_root exists so tests can point at a fixture instead of the live /proc.
 * Pass "/proc" in production.
 *
 * Returns 0 when nothing could be measured, including the case where root_pid
 * itself is not running. Callers must treat 0 as "not measured", never as
 * "uses no memory". */
guint64 nion_memory_tree_rss(const gchar *proc_root, gint root_pid);

/* Human-readable size, for example "312 MB" or "1.1 GB". Returns NULL for 0,
 * which is how "not measured" is signalled; callers must render their own words
 * instead of printing "0 B". */
gchar *nion_memory_human(guint64 bytes);

/* Value, e.g. "312 MB", plus the sentence under it. Both newly allocated.
 * bytes == 0 yields the "not measured" pair rather than a number. */
void nion_memory_tile_text(guint64 bytes, guint tabs, guint suspended,
                           gchar **value, gchar **detail);

#endif
