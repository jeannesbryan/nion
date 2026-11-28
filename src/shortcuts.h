#ifndef NION_SHORTCUTS_H
#define NION_SHORTCUTS_H

#include <glib.h>

/* Keyboard shortcut reference (v2.3.12).
 *
 * 27 actions have accelerators and the start page names only three of them, so
 * most of the keyboard surface is discoverable only by opening the menu and
 * reading its right-hand column.
 *
 * The important design rule: this table does not store keystrokes. It stores
 * which action a row describes, and the window asks GTK for that action's
 * accelerators at display time. A keystroke copied into a documentation table is
 * a second source of truth that drifts the first time someone rebinds an action;
 * the test below exists to keep the table complete, not to keep two copies of the
 * same string in step.
 *
 * GTK-free so the table can be checked against src/main.c without a display.
 */

typedef struct {
    const gchar *action;  /* GAction name, for example "win.new-tab" */
    const gchar *title;   /* what it does, in the user's words */
    const gchar *section; /* grouping header, for example "Tabs" */
} NionShortcutEntry;

guint nion_shortcuts_count(void);
const NionShortcutEntry *nion_shortcuts_entry(guint index);

/* Sections in the order the window should show them. */
guint nion_shortcuts_section_count(void);
const gchar *nion_shortcuts_section(guint index);

#endif
