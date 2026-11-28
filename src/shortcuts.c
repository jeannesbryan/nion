#include "shortcuts.h"

/* One row per action that has an accelerator. Keystrokes are deliberately absent:
 * see the note in the header. Titles carry no shortcut text either, for the same
 * reason the menu labels stopped doing it in 2.3.9: the keystroke is rendered by
 * GTK next to the title, and repeating it in words would print it twice. */

static const gchar *const sections[] = {
    "Tabs",
    "Navigation",
    "Page",
    "Data and privacy",
    "Library",
    "Window",
};

static const NionShortcutEntry entries[] = {
    { "win.new-tab",           "Open a new tab",                    "Tabs" },
    { "win.close-tab",         "Close the current tab",             "Tabs" },
    { "win.reopen-closed-tab", "Reopen the last closed tab",        "Tabs" },
    { "win.next-tab",          "Go to the next tab",                "Tabs" },
    { "win.previous-tab",      "Go to the previous tab",            "Tabs" },
    { "win.show-all-tabs",     "List every open tab and filter it", "Tabs" },

    { "win.focus-location",    "Focus the address bar",             "Navigation" },
    { "win.back",              "Go back",                           "Navigation" },
    { "win.forward",           "Go forward",                        "Navigation" },
    { "win.reload",            "Reload the page",                   "Navigation" },
    { "win.hard-reload",       "Reload without the cache",          "Navigation" },

    { "win.find",              "Find on this page",                 "Page" },
    { "win.zoom-in",           "Zoom in",                           "Page" },
    { "win.zoom-out",          "Zoom out",                          "Page" },
    { "win.zoom-reset",        "Reset the zoom level",              "Page" },
    { "win.reader-mode",       "Switch reader mode",                "Page" },
    { "win.print",             "Print or save as PDF",              "Page" },

    { "win.data-saver",        "Data Saver for this tab",           "Data and privacy" },
    { "win.free-memory",       "Suspend every background tab now",  "Data and privacy" },
    { "win.new-identity",      "Start over with a new identity",     "Data and privacy" },

    { "win.downloads",         "Open downloads",                    "Library" },
    { "win.bookmark-page",     "Bookmark this page",                "Library" },
    { "win.history",           "Open history",                      "Library" },
    { "win.save-for-later",    "Save this page for later",          "Library" },
    { "win.reading-list",      "Open the reading list",             "Library" },

    { "win.private-window",    "Open a private window",             "Window" },
    { "win.fullscreen",        "Toggle full screen",                "Window" },
    /* The reference documents itself. The table test found this row missing,
     * which is the least useful kind of omission: the key that opens the list
     * would have been the one key the list did not mention. */
    { "win.shortcuts",         "Show this list of shortcuts",       "Window" },
};

guint
nion_shortcuts_count(void)
{
    return G_N_ELEMENTS(entries);
}

const NionShortcutEntry *
nion_shortcuts_entry(guint index)
{
    if (index >= G_N_ELEMENTS(entries))
        return NULL;
    return &entries[index];
}

guint
nion_shortcuts_section_count(void)
{
    return G_N_ELEMENTS(sections);
}

const gchar *
nion_shortcuts_section(guint index)
{
    if (index >= G_N_ELEMENTS(sections))
        return NULL;
    return sections[index];
}
