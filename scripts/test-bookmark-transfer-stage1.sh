#!/usr/bin/env bash
# Bookmark export and import (v2.3.13).
#
# Part 1 runs the real production module: round trip, refusals, and honest
#         counting. AddressSanitizer runs too, because an ownership mistake in the
#         title handling produced a double free that a plain count did not show.
# Part 2 checks the wiring: buttons exist, the actions reach the transfer module,
#         and the report counts what it claims.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
# The tests write bookmarks exports into $TMPDIR with g_file_open_tmp. A test that
# crashes (a mutation with a double free does) cannot clean up after itself, so the
# harness does it: leaving fixtures in /tmp is litter, and on a machine with a full
# disk it is failing litter.
BM_TMP_PATTERN="${TMPDIR:-/tmp}/nion-bmtest-*.ini"
trap 'rm -rf "$BUILD_DIR"; rm -f $BM_TMP_PATTERN' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"

# types.h pulls in GTK and WebKit for the shared limits, so the headers are needed
# even though nothing here opens a window.
DEP_CFLAGS="$(pkg-config --cflags glib-2.0 gio-2.0 gtk4 webkitgtk-6.0 2>/dev/null || true)"
[[ -n "$DEP_CFLAGS" ]] || fail "GTK/WebKit headers are not available (needed by src/types.h)"
GLIB_LIBS="$(pkg-config --libs glib-2.0 gio-2.0)"

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $DEP_CFLAGS \
       -o "$out" \
       "$ROOT/tests/bookmark_transfer_test.c" \
       "$dir/src/bookmark-transfer.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "transfer tests did not compile"; }
run_clean "bookmark transfer" "$BUILD_DIR/t"
pass "round trip, refusals and counting, compiled from src/bookmark-transfer.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "transfer tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "transfer under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error exporting or importing (AddressSanitizer)"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/bookmark-transfer.c" "$SRC/bookmark-transfer.h"; then
    fail "src/bookmark-transfer.c includes GTK/WebKit directly"
fi
pass "the transfer module itself needs no GTK"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import os
import re
import sys

src, meson_path = sys.argv[1], sys.argv[2]
meson = open(meson_path, encoding="utf-8").read()
bmarks = open(os.path.join(src, "bookmarks.c"), encoding="utf-8").read()
bmarks_h = open(os.path.join(src, "bookmarks.h"), encoding="utf-8").read()

problems = []

if "'src/bookmark-transfer.c'" not in meson:
    problems.append("meson.build does not build src/bookmark-transfer.c")

# The UI must offer both directions, or the feature is unreachable.
for label, why in [
    ('"Export…"', "the bookmarks window has no export button"),
    ('"Import…"', "the bookmarks window has no import button"),
]:
    if label not in bmarks:
        problems.append(why)

for signal in ("on_bookmarks_export_clicked", "on_bookmarks_import_clicked"):
    if f'G_CALLBACK({signal})' not in bmarks:
        problems.append(f"{signal} is never connected, so its button does nothing")

# The buttons must reach the transfer module, not reimplement it.
if not re.search(r"nion_bookmarks_export_to\(", bmarks):
    problems.append("the export button does not call the export path")
if not re.search(r"nion_bookmarks_import_from\(", bmarks):
    problems.append("the import button does not call the import path")

# Every kind of skip must reach the user. A partial import that reads like a
# complete one is the failure mode this feature exists to avoid.
report = re.search(r"nion_bookmarks_report_import\(.*?\n\}", bmarks, re.S)
if not report:
    problems.append("there is no import report")
else:
    body = report.group(0)
    for field, why in [
        ("duplicate", "a duplicate entry is not mentioned in the report"),
        ("invalid_uri", "an invalid address is not mentioned in the report"),
        ("oversized", "an oversized address is not mentioned in the report"),
        ("over_limit", "entries left out by the list limit are not mentioned"),
        ("result->added", "the report does not state how many were added"),
    ]:
        if field not in body:
            problems.append(why)

# Import must be followed by a save, or the additions vanish on restart.
import_fn = re.search(r"nion_bookmarks_import_from\(.*?\n\}\n", bmarks, re.S)
if not import_fn:
    problems.append("bookmarks.c has no nion_bookmarks_import_from")
else:
    body = import_fn.group(0)
    if "nion_save_bookmarks(" not in body:
        problems.append("an import is not saved, so it is lost when NiOn exits")
    if "nion_update_bookmark_button(" not in body:
        problems.append("the toolbar state is not refreshed after an import")

# Public declarations must match the definitions, or the UI cannot link.
for decl in ("nion_bookmarks_export_to", "nion_bookmarks_import_from",
             "NionBookmarkImportResult"):
    if decl not in bmarks_h:
        problems.append(f"{decl} is not declared in bookmarks.h")

# Nothing here may reach the network. The README promises no sync; a stray curl or
# HTTP client in this path would quietly break that promise.
for banned in ("curl", "http_request", "soup_session", "WebKitNetworkSession"):
    if banned in bmarks.split("v2.3.13")[-1]:
        problems.append(f"the transfer path mentions {banned}, which would make "
                        "this a network feature")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print("PASS: buttons, wiring, report fields and the no-network rule are all in place")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    # A simple counter, not a slug built from the label: an earlier version piped
    # the label through tr and rewrote the slashes in $BUILD_DIR too, so rm was
    # handed "-tmp-..." and the mutation never ran.
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/bookmark-transfer.c" "$ROOT/src/bookmark-transfer.h" \
       "$ROOT/src/navigation.c" "$ROOT/src/navigation.h" \
       "$ROOT/src/util.c" "$ROOT/src/util.h" "$ROOT/src/types.h" "$dir/src/"
    python3 - "$dir/src/bookmark-transfer.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# Accepting a file this build does not understand.
mutate "newer format accepted" \
    '    if (format != NION_BOOKMARK_EXPORT_FORMAT) {|||    if (FALSE) {'

# Letting a storage file through as if it were an export. The mutation drops the
# check rather than the return, because removing the return alone makes
# g_key_file_free run twice: that crashes for a reason I introduced, which would
# "catch" the mutation without saying anything about the code under test.
mutate "storage file treated as export" \
    '    if (local) {|||    if (FALSE) {'

# Counting what was offered instead of what was written: the file would claim an
# entry that is not in it.
mutate "export counts skipped entries" \
    '        if (!item->uri || !*item->uri)
            continue;|||        if (!item->uri)
            continue;'

# Dropping invalid addresses silently, so a partial import looks complete.
# v2.4.0 #1 moved this rule into the shared validator (one copy for the NiOn
# export and the Netscape import), so the mutation follows it there.
mutate "invalid address not counted" \
    '        if (stats) {
            if (strlen(uri) > NION_MAX_SAVED_URI_BYTES)
                stats->oversized++;
            else
                stats->invalid_uri++;
        }|||        (void)0;'

# The double free that ASAN caught: freeing a title the entry now owns.
mutate "title freed after being taken over" \
    '    if (title && *title) {
        entry->title = title;
    } else {
        entry->title = g_strdup(uri);
        g_free(title);
    }|||    entry->title = (title && *title) ? title : g_strdup(uri);
    g_free(title);'

echo "NiOn BOOKMARK TRANSFER (v2.3.13): PASS"
