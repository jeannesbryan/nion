#!/usr/bin/env bash
# Menu labels and shortcuts (v2.3.9).
#
# The eye test on 2.3.7 found every shortcut printed twice: "History (Ctrl+H)"
# in the label, and "Ctrl+H" again in the accelerator column GtkMenuButton draws
# from the action's registered accelerator. The label must therefore carry the
# name only.
#
# Removing the text from the label is only correct while the accelerator is
# still registered, or the shortcut would vanish from the menu completely. So
# this test asserts both halves, and mutates both: a label that spells the
# shortcut out, and an action whose accelerator was dropped.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v python3 >/dev/null 2>&1 || fail "python3 is missing"

check() {
    local dir="$1"
    python3 - "$dir/src/ui.c" "$dir/src/main.c" <<'PY'
import re
import sys

ui = open(sys.argv[1], encoding="utf-8").read()
main_c = open(sys.argv[2], encoding="utf-8").read()

problems = []

# Every menu item is appended with g_menu_append(menu, LABEL, ACTION).
appends = re.findall(r'g_menu_append\(\s*menu\s*,\s*([^,]+?)\s*,\s*"win\.([a-z0-9-]+)"\s*\)', ui)
if len(appends) < 15:
    problems.append(f"only {len(appends)} menu items were found, so this check is not "
                    "looking at the real menu")

for label_expr, action in appends:
    # A literal label that spells out a shortcut duplicates the accelerator
    # column. Skip anything that is not a plain literal (a ternary choosing
    # between two labels is still checked through its literals below).
    for literal in re.findall(r'"([^"]*)"', label_expr):
        if re.search(r'\b(Ctrl|Alt|Shift|Super)\+', literal):
            problems.append(f"the menu label for win.{action} spells out its "
                            f"shortcut: {literal!r}")

# The accelerator is the single source of truth, so it has to be registered for
# each action whose label no longer names it. This has to be checked
# structurally: looking for the keystroke anywhere in main.c would pass even
# when the accelerator belongs to a different action, which is exactly the
# mutation that slipped through on the first attempt.
required = {
    "win.history": "<Primary>h",
    "win.save-for-later": "<Primary><Shift>s",
    "win.reading-list": "<Primary><Shift>b",
    "win.data-saver": "<Primary><Shift>d",
}

# gtk_application_set_accels_for_action(app->application, "win.x", some_accels)
bound = dict(re.findall(
    r'gtk_application_set_accels_for_action\(\s*app->application\s*,\s*"([^"]+)"\s*,\s*(\w+)\s*\)',
    main_c))

arrays = {}
for name, body in re.findall(r'const gchar \*(\w+)\[\]\s*=\s*\{(.*?)\};', main_c, re.S):
    arrays[name] = body

for action, accel in required.items():
    if f'"{action}"' not in main_c:
        problems.append(f"{action} is not registered in main.c")
        continue
    variable = bound.get(action)
    if not variable:
        problems.append(f"{action} has no accelerator bound to it, so its menu row "
                        "would show no shortcut at all")
        continue
    if variable not in arrays:
        problems.append(f"{action} points at {variable}, which is not an accelerator "
                        "array in main.c")
        continue
    if accel not in arrays[variable]:
        problems.append(f"{action} is bound to {variable}, which does not contain "
                        f"{accel}")

# A menu item must still name an action, or it becomes a dead row.
actions_in_ui = {"win." + action for _, action in appends}
for action in required:
    if action not in actions_in_ui:
        problems.append(f"{action} never reaches the menu")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print(f"PASS: {len(appends)} menu labels carry no shortcut text, and every "
      "shortcut is still registered")
PY
}

check "$ROOT" || exit 1

# ---------------------------------------------------------------- mutations
mutate() {
    local label="$1" file="$2" old="$3" new="$4"
    local dir="$BUILD_DIR/mut-$(echo "$label" | tr ' %' '--')"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/ui.c" "$ROOT/src/main.c" "$dir/src/"
    python3 - "$dir/src/$file" "$old" "$new" <<'PY' || fail "mutation '$label' could not be applied"
import sys
path, old, new = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(path, encoding="utf-8").read()
if old not in text:
    sys.exit(1)
open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))
PY
    if check "$dir" >"$dir/out.log" 2>&1; then
        cat "$dir/out.log" >&2
        fail "mutation '$label' survived: the check does not catch it"
    fi
    pass "mutation caught: $label"
}

mutate "shortcut spelled out in a label" ui.c \
    'g_menu_append(menu, "History", "win.history");' \
    'g_menu_append(menu, "History (Ctrl+H)", "win.history");'

mutate "accelerator removed while its label stays bare" main.c \
    'gtk_application_set_accels_for_action(app->application, "win.data-saver",' \
    'gtk_application_set_accels_for_action(app->application, "win.data-saver-disabled",'

mutate "menu row for reading list dropped" ui.c \
    'g_menu_append(menu, "Reading List", "win.reading-list");' \
    '/* row removed */;'

echo "NiOn MENU LABELS (v2.3.9): PASS"
