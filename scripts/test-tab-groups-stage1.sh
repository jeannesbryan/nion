#!/usr/bin/env bash
# Named tab groups: save the open tabs, reopen them later (v2.4.0, #6).
#
# Part 1 links the real src/tab-groups.c: name cleaning, the round trip, what is
#         refused on the way in, what a hand-edited file may do, and proof that a
#         group name is never a path component.
# Part 1b repeats it under AddressSanitizer (ownership of names and URI arrays).
# Part 2 asserts the wiring: the menu reaches the actions, pinned tabs are left
#         out, a group opens all of its addresses, and a Private Window refuses.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
TG_TMP_PATTERN="${TMPDIR:-/tmp}/nion-tabgroups-*"
trap 'rm -rf "$BUILD_DIR"; rm -rf $TG_TMP_PATTERN' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"
DEP_CFLAGS="$(pkg-config --cflags gtk4 webkitgtk-6.0 2>/dev/null || true)"
[[ -n "$DEP_CFLAGS" ]] || fail "GTK/WebKit headers are not available (needed by src/types.h)"
GLIB_LIBS="$(pkg-config --libs glib-2.0 gio-2.0)"

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $DEP_CFLAGS \
       -o "$out" \
       "$ROOT/tests/tab_groups_test.c" \
       "$dir/src/tab-groups.c" \
       "$dir/src/navigation.c" \
       "$dir/src/util.c" \
       $GLIB_LIBS 2>"$BUILD_DIR/cc.log"
}

run_clean() {
    local label="$1" bin="$2"
    "$bin" >"$BUILD_DIR/run.log" 2>&1
    local rc=$?
    cat "$BUILD_DIR/run.log"
    [[ $rc -eq 0 ]] || { cat "$BUILD_DIR/cc.log" >&2; fail "$label failed (exit $rc)"; }
    grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || fail "$label did not report a clean run"
    grep -q "AddressSanitizer" "$BUILD_DIR/run.log" && fail "$label reported an AddressSanitizer finding"
    return 0
}

# ---------------------------------------------------------------- part 1
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "tab group tests did not compile"; }
run_clean "tab groups" "$BUILD_DIR/t"
pass "names, round trip, refusals and the no-path rule, compiled from src/tab-groups.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "tab group tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "tab groups under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error storing or reading groups (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import re
import sys

src, meson_path = sys.argv[1], sys.argv[2]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
groups = read("tab-groups.c")
groups_h = read("tab-groups.h")
ui = read("ui.c")
ui_h = read("ui.h")
main_c = read("main.c")
app = read("app.c")
types = read("types.h")
readme = open(f"{src}/../README.md", encoding="utf-8").read()
meson = open(meson_path, encoding="utf-8").read()

problems = []

if "'src/tab-groups.c'" not in meson:
    problems.append("meson.build does not build src/tab-groups.c")

# Reachable from the menu, or the feature exists for nobody.
for action in ("save-tab-group", "open-tab-groups"):
    if f'"{action}"' not in main_c:
        problems.append(f"action {action} is not registered")
    if f"win.{action}" not in ui:
        problems.append(f"the menu never points at win.{action}")
for fn in ("action_save_tab_group", "action_open_tab_groups"):
    if fn not in ui_h:
        problems.append(f"{fn} is not declared in ui.h")

# Pinned tabs belong to the session, not to a reading set.
collect = re.search(r"static GPtrArray \*nion_tab_group_collect\([^)]*\)\n\{(.*?)\n\}", ui, re.S)
if not collect:
    problems.append("ui.c has no title collection helper")
else:
    body = collect.group(0)
    if "tab->pinned" not in body:
        problems.append("pinned tabs would be written into a group")
    if "nion_tab_recorded_uri" not in body:
        problems.append("the address is taken from somewhere other than the recorded URI")

# A group opens all of its addresses. Opening only the first would be a button
# that means something else than the feature.
# Anchored at the opening brace of the definition: the first match was the
# forward declaration, and the check then inspected the wrong function.
open_all = re.search(r"static void on_tab_group_open_all_clicked\([^)]*\)\n\{(.*?)\n\}", ui, re.S)
if not open_all:
    problems.append("ui.c has no open-all handler")
else:
    body = open_all.group(0)
    if "for (guint u = 0; u < group->n_uris; u++)" not in body:
        problems.append("opening a group does not walk its addresses")
    if "nion_new_tab(app, group->uris[u], FALSE)" not in body:
        problems.append("a group's addresses are not opened as tabs")

# A Private Window must not write its addresses anywhere.
save = re.search(r"static void nion_tab_groups_save\([^)]*\)\n\{(.*?)\n\}", ui, re.S)
if not save:
    problems.append("ui.c has no save path")
if "if (!app->tab_groups_file)" not in ui:
    problems.append("a Private Window is not refused, so it could write groups to disk")
if 'g_signal_connect_swapped(entry, "activate"' in ui:
    problems.append("Return in the save dialog passes the entry as the app and crashes")
if "app->tab_groups_file = g_strdup(owner->tab_groups_file)" in app:
    problems.append("a Private Window inherits the tab group file")

# Validation in both directions.
if "nion_validate_uri" not in groups:
    problems.append("addresses are not validated")
if groups.count("nion_validate_uri") < 2:
    problems.append("addresses are validated on only one of the two paths")
if "NION_TAB_GROUP_NAME_MAX_CHARS" not in groups:
    problems.append("group names are not bounded")

# The group name is never used to build a path.
if "g_build_filename" in groups:
    problems.append("the storage path is built inside the group module")

if "tab group" not in readme.lower():
    problems.append("README does not mention tab groups")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: reachable, pinned tabs excluded, all addresses opened, private windows refused")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/tab-groups.c" "$SRC/tab-groups.h" "$SRC/navigation.c" \
       "$SRC/navigation.h" "$SRC/util.c" "$SRC/util.h" "$SRC/types.h" "$dir/src/"
    python3 - "$dir/src/tab-groups.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
import sys
path, expr = sys.argv[1], sys.argv[2]
old, new = expr.split("|||")
text = open(path, encoding="utf-8").read()
if old not in text:
    sys.exit(1)
open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))
PY
    build "$dir" "$dir/test" || { cat "$BUILD_DIR/cc.log" >&2; fail "mutation '$label' did not compile"; }
    if "$dir/test" >"$dir/run.log" 2>&1; then
        cat "$dir/run.log" >&2
        fail "mutation '$label' survived: the harness does not catch it"
    fi
    pass "mutation caught: $label"
}

# Names unbounded: one long pasted line becomes a 10 KB INI value.
mutate "name length bound removed" \
    '    if (g_utf8_strlen(out->str, -1) > NION_TAB_GROUP_NAME_MAX_CHARS) {
        const gchar *cut = g_utf8_offset_to_pointer(out->str, NION_TAB_GROUP_NAME_MAX_CHARS);
        g_string_truncate(out, (gsize)(cut - out->str));
    }|||'

# Control characters kept: a newline in a name would split the INI file.
mutate "control characters kept in a name" \
    '        if (g_unichar_isspace(c) || g_unichar_iscntrl(c)) {
            pending_space = TRUE;
            continue;
        }|||'

# Validation dropped on the way in: a javascript: address is stored and later
# opened as a page.
mutate "addresses not validated on write" \
    '            gchar *message = NULL;
            gboolean valid = nion_validate_uri(uri, &message);
            g_free(message);
            if (valid)
                g_ptr_array_add(kept, g_strdup(uri));|||            g_ptr_array_add(kept, g_strdup(uri));'

# Validation dropped on the way out: a hand-edited file can make NiOn load
# something the address bar would refuse.
mutate "addresses not validated on read" \
    '            gchar *message = NULL;
            gboolean valid = strlen(uri) <= NION_MAX_SAVED_URI_BYTES &&
                             nion_validate_uri(uri, &message);
            g_free(message);|||            gboolean valid = TRUE;'

# A group that opens nothing offered as an entry.
mutate "empty groups kept" \
    '        if (kept->len == 0) {
            g_ptr_array_free(kept, TRUE);
            g_free(name);
            continue; /* an entry that opens nothing is not stored */
        }|||'

# A missing file treated as corrupt: a fresh profile would start with an error.
mutate "missing file treated as an error" \
    '    if (!g_file_test(path, G_FILE_TEST_EXISTS))
        return TRUE;|||'

echo "NiOn NAMED TAB GROUPS (v2.4.0 #6): PASS"
