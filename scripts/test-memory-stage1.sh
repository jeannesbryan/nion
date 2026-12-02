#!/usr/bin/env bash
# Memory reporting and "free memory now" (v2.3.11).
#
# Part 1 runs the real production module against a /proc fixture.
# Part 2 checks the wiring: the dashboard has the tile, the menu has the action,
#         and the action can only ever free memory (it must refuse the tab the
#         user is looking at, pinned tabs, and pages that hold no content).
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT
# The /proc fixtures are made with g_dir_make_tmp(), which honours TMPDIR.
# Pointing it inside BUILD_DIR keeps them in what the trap removes: one run
# used to leave 24 nion-memtest-* directories in /tmp. Same pattern as
# test-history-stage1.sh and test-data-saver-stage1.sh.
export TMPDIR="$BUILD_DIR/tmp"
mkdir -p "$TMPDIR"

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"
GLIB_CFLAGS=$(pkg-config --cflags glib-2.0)
GLIB_LIBS=$(pkg-config --libs glib-2.0)

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/memory_report_test.c" \
       "$dir/src/memory-report.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "memory tests did not compile"; }
run_clean "memory report" "$BUILD_DIR/t"
pass "RSS parsing and wording, compiled from src/memory-report.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "memory tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "memory report under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error reading a process tree (AddressSanitizer)"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/memory-report.c" "$SRC/memory-report.h"; then
    fail "the memory module includes GTK/WebKit, so it cannot be tested headless"
fi
pass "the memory module has no GTK dependency"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import os
import re
import sys

src, meson_path = sys.argv[1], sys.argv[2]
meson = open(meson_path, encoding="utf-8").read()
dash = open(os.path.join(src, "privacy-dashboard.c"), encoding="utf-8").read()
dash_h = open(os.path.join(src, "privacy-dashboard.h"), encoding="utf-8").read()
ui = open(os.path.join(src, "ui.c"), encoding="utf-8").read()
main_c = open(os.path.join(src, "main.c"), encoding="utf-8").read()
tabs = open(os.path.join(src, "tabs.c"), encoding="utf-8").read()

problems = []

if "'src/memory-report.c'" not in meson:
    problems.append("meson.build does not build src/memory-report.c")

# The tile must exist and must be fed by a real measurement.
if "memory_bytes" not in dash_h:
    problems.append("the dashboard facts carry no memory reading")
if 'add_tile(dashboard, "Memory"' not in dash:
    problems.append("the dashboard has no Memory tile")
if "nion_memory_tile_text(" not in dash:
    problems.append("the Memory tile does not use the shared wording module")
if 'nion_memory_tree_rss("/proc"' not in ui:
    problems.append("the start page does not measure memory from /proc")

# A failed reading must not be presented as a measured value.
if "facts->memory_bytes > 0 ? NION_DASH_KNOWN : NION_DASH_UNKNOWN" not in dash:
    problems.append("an unmeasured memory figure is not marked unknown")

# The action exists, is reachable, and is bound to a shortcut.
for needle, why in [
    ('{ "free-memory", action_free_memory', "win.free-memory is not registered as an action"),
    ('gtk_application_set_accels_for_action(app->application, "win.free-memory"',
     "Free memory has no keyboard shortcut bound to it"),
    ('"Free Memory Now", "win.free-memory"', "the menu has no Free Memory Now row"),
]:
    if needle not in main_c and needle not in ui:
        problems.append(why)

# The on-demand suspend must keep every safety of the automatic sweep. This is a
# source check because the function needs a real notebook to run, but the guards
# it must keep are exactly the ones written here.
fn = re.search(r"guint nion_suspend_background_tabs\(NionApp \*app\)(.*?)\n\}\n", tabs, re.S)
if not fn:
    problems.append("tabs.c has no nion_suspend_background_tabs")
else:
    body = fn.group(1)
    for guard, why in [
        ("i == current", "the current tab could be suspended, which would throw away what the user is reading"),
        ("tab->discarded", "an already suspended tab is processed again"),
        ("tab->pinned", "a pinned tab could be suspended"),
        ("tab->home_page", "the start page could be suspended"),
        ("tab->error_page", "an error page could be suspended"),
        ("tab->web_process_terminated", "a crashed page could be suspended again"),
        ("return suspended", "the action does not report how many tabs it suspended"),
        ("if (tab->discarded)\n            suspended++",
         "a tab is counted as suspended even when nion_tab_discard refused it, "
         "so the action could report a saving that never happened"),
    ]:
        if guard not in body:
            problems.append(why)

# ...and it must not reproduce the idle condition it exists to bypass.
if fn and "NION_TAB_DISCARD_AFTER_MS" in fn.group(1):
    problems.append("the on-demand suspend still waits for the idle timeout")

# The action reports what it did, so a test can assert a count rather than a click.
if 'free-memory suspended=%u tabs=%u' not in main_c:
    problems.append("the action does not log how many tabs it suspended")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print("PASS: dashboard tile, action, shortcut and the suspend guards are wired")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    local dir="$BUILD_DIR/mut-$(echo "$label" | tr ' %' '--')"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/memory-report.c" "$ROOT/src/memory-report.h" "$dir/src/"
    python3 - "$dir/src/memory-report.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
import sys
path, expr = sys.argv[1], sys.argv[2]
old, new = expr.split("|||")
text = open(path, encoding="utf-8").read()
if old not in text:
    sys.exit(1)
open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))
PY
    build "$dir" "$dir/test" || fail "mutation '$label' did not compile"
    if "$dir/test" >"$dir/run.log" 2>&1; then
        cat "$dir/run.log" >&2
        fail "mutation '$label' survived: the harness does not catch it"
    fi
    pass "mutation caught: $label"
}

# The bug this feature must not introduce: a reassuring number nobody measured.
mutate "unmeasured reports 0 B" \
    '    if (bytes == 0)
        return NULL;|||    if (bytes == 0)
        return g_strdup("0 B");'

# Counting only the browser process, not its page processes, would understate
# memory by an order of magnitude on any real page.
mutate "children not walked" \
    '    GPtrArray *tree = collect_tree(proc_root, root_pid);|||    GPtrArray *tree = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(tree, g_strdup_printf("%d", root_pid));'

# Reading the parent from the first ')' breaks on any command name with parens.
mutate "parent read from first paren" \
    '    const gchar *close_paren = strrchr(contents, '"'"')'"'"');|||    const gchar *close_paren = strchr(contents, '"'"')'"'"');'

# Claiming free RAM instead of resident memory would be a different, wrong claim.
mutate "calls resident memory free RAM" \
    '"Resident memory of NiOn and its page processes. "
            "%u of %u tabs are suspended and have given their memory back."|||"Free RAM: %u of %u tabs released."'

echo "NiOn MEMORY (v2.3.11): PASS"
