#!/usr/bin/env bash
# Tab overflow heading (v2.3.10).
#
# The menu printed "1 tabs" and "0 of 1 tabs match". The wording was written at
# the call site in tabs.c, where nothing could exercise it, so it is now a
# GTK-free module and this script tests the real production file.
#
# Part 1 runs the module, Part 2 checks the wiring (the menu really uses it and
# no second copy of the sentence survives), Part 3 mutation-tests Part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"
GLIB_CFLAGS=$(pkg-config --cflags glib-2.0)
GLIB_LIBS=$(pkg-config --libs glib-2.0)

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra \
       -I"$dir/src" \
       "$@" \
       $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/tab_count_label_test.c" \
       "$dir/src/tab-count-label.c" \
       $GLIB_LIBS 2>"$BUILD_DIR/cc.log"
}

run_clean() {
    local label="$1" bin="$2"
    "$bin" >"$BUILD_DIR/run.log" 2>&1
    local rc=$?
    cat "$BUILD_DIR/run.log"
    [[ $rc -eq 0 ]] || { cat "$BUILD_DIR/cc.log" >&2; fail "$label failed (exit $rc)"; }
    grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || \
        fail "$label did not report a clean run"
    if grep -q "AddressSanitizer" "$BUILD_DIR/run.log"; then
        fail "$label reported an AddressSanitizer finding"
    fi
}

# ---------------------------------------------------------------- part 1
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "heading tests did not compile"; }
run_clean "tab overflow heading" "$BUILD_DIR/t"
pass "heading wording, compiled from src/tab-count-label.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "heading tests did not compile with -fsanitize=address"
}
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "heading under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error building the heading (AddressSanitizer)"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/tab-count-label.c" "$SRC/tab-count-label.h"; then
    fail "src/tab-count-label.c or its header includes GTK/WebKit"
fi
pass "the heading module has no GTK dependency"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import os
import re
import sys

src = sys.argv[1]
meson = open(sys.argv[2], encoding="utf-8").read()
tabs = open(os.path.join(src, "tabs.c"), encoding="utf-8").read()

problems = []

if "'src/tab-count-label.c'" not in meson:
    problems.append("meson.build does not list src/tab-count-label.c")

rebuild = re.search(r"void nion_rebuild_tab_overflow\(NionApp \*app\)(.*?)\n\}\n", tabs, re.S)
if not rebuild:
    problems.append("tabs.c has no nion_rebuild_tab_overflow body")
else:
    body = rebuild.group(1)
    if "nion_tab_overflow_heading(" not in body:
        problems.append("the menu builds its heading somewhere else instead of the shared module")
    # The sentences that produced the bug must not survive anywhere in tabs.c,
    # or there would be two sources of truth and one of them would drift again.
    for dead in ('"%d tabs"', '"%d tabs \\u00b7 %u not visible"', '"%u of %d tabs match"'):
        if dead in tabs:
            problems.append("tabs.c still contains the old heading text " + dead)
    # The heading has to reach the log, or the window test cannot see what the
    # user reads.
    if "heading=[" not in body:
        problems.append("the debug line does not report the heading it drew")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print("PASS: the menu uses the shared heading module and the old sentences are gone")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    local dir="$BUILD_DIR/mut-$(echo "$label" | tr ' %' '--')"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/tab-count-label.c" "$ROOT/src/tab-count-label.h" "$dir/src/"
    python3 - "$dir/src/tab-count-label.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# The original bug: the word is always plural.
mutate "every count says tabs" \
    '    return n == 1 ? "tab" : "tabs";|||    return "tabs";'

# The verb stops agreeing with the noun.
mutate "verb never agrees" \
    '    return n == 1 ? "matches" : "match";|||    return "match";'

# Reporting the open total while filtering, which reads as missing rows.
mutate "filter reports the total as matches" \
    '        return g_strdup_printf("%d of %d %s %s", shown, pages,|||        return g_strdup_printf("%d of %d %s %s", pages, pages,'

# Dropping the filter branch entirely.
mutate "filtering ignored" \
    '    if (filtering) {|||    if (FALSE) {'

echo "NiOn TAB COUNT LABEL (v2.3.10): PASS"
