#!/usr/bin/env bash
# Importing Firefox / Chrome bookmark files (v2.4.0, #1).
#
# Part 1 links the real src/bookmark-transfer.c and runs it over real exports:
#         a Firefox profile file, a Safari export and a Chrome/Google export, plus
#         two clearly-labelled derivations (see tests/fixtures/bookmarks/README.md).
# Part 1b repeats it under AddressSanitizer, because this module hands ownership of
#         URIs and titles around and a borrowing mistake shows up as a stale read.
# Part 2 asserts the wiring a harness cannot see: the dialog names the formats,
#         an import is saved and the toolbar refreshed, a partial import is reported.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
FIXTURES="$ROOT/tests/fixtures/bookmarks"
BUILD_DIR="$(mktemp -d)"
# The harness writes its own temporary directory; a mutation that crashes cannot
# clean up after itself, so the trap does it.
BM_TMP_PATTERN="${TMPDIR:-/tmp}/nion-bmfix-*"
trap 'rm -rf "$BUILD_DIR"; rm -rf $BM_TMP_PATTERN' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"
[[ -d "$FIXTURES" ]] || fail "bookmark fixtures are missing"
[[ -s "$FIXTURES/README.md" ]] || fail "the fixtures have no provenance note"

DEP_CFLAGS="$(pkg-config --cflags gtk4 webkitgtk-6.0 2>/dev/null || true)"
[[ -n "$DEP_CFLAGS" ]] || fail "GTK/WebKit headers are not available (needed by src/types.h)"
GLIB_LIBS="$(pkg-config --libs glib-2.0 gio-2.0)"

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $DEP_CFLAGS \
       -o "$out" \
       "$ROOT/tests/bookmark_netscape_test.c" \
       "$dir/src/bookmark-transfer.c" \
       "$dir/src/navigation.c" \
       "$dir/src/util.c" \
       $GLIB_LIBS 2>"$BUILD_DIR/cc.log"
}

run_clean() {
    local label="$1" bin="$2"
    "$bin" "$FIXTURES" >"$BUILD_DIR/run.log" 2>&1
    local rc=$?
    cat "$BUILD_DIR/run.log"
    [[ $rc -eq 0 ]] || { cat "$BUILD_DIR/cc.log" >&2; fail "$label failed (exit $rc)"; }
    grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || fail "$label did not report a clean run"
    grep -q "AddressSanitizer" "$BUILD_DIR/run.log" && fail "$label reported an AddressSanitizer finding"
    return 0
}

# ---------------------------------------------------------------- part 1
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "netscape import tests did not compile"; }
run_clean "Netscape bookmark import" "$BUILD_DIR/t"
pass "real Firefox/Safari/Chrome exports, entities, folder depth, caps, and the NiOn path"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "netscape import tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "Netscape import under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error importing (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import re
import sys

src, meson_path = sys.argv[1], sys.argv[2]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
transfer = read("bookmark-transfer.c")
transfer_h = read("bookmark-transfer.h")
bmarks = read("bookmarks.c")
meson = open(meson_path, encoding="utf-8").read()
readme = open(f"{src}/../README.md", encoding="utf-8").read()

problems = []

# The feature must be routed by content, inside the function the UI already calls.
read_file = re.search(r"nion_bookmarks_read_file\(.*?\n\}", transfer, re.S)
if not read_file:
    problems.append("src/bookmark-transfer.c has no nion_bookmarks_read_file")
else:
    body = read_file.group(0)
    if "nion_bookmarks_content_is_netscape" not in body:
        problems.append("read_file never checks for the Netscape format")
    if "nion_bookmarks_parse_netscape" not in body:
        problems.append("read_file never calls the Netscape parser")

# One validator, two formats: if the Netscape path grew its own URI check, a rule
# added to one would silently not apply to the other.
if transfer.count("nion_validate_uri") != 1:
    problems.append("URI validation appears %d times; it must live in one place" % transfer.count("nion_validate_uri"))

# Bounds must be reached from the public entry points.
for symbol in ("nion_bookmarks_content_is_netscape", "nion_bookmarks_parse_netscape"):
    if symbol not in transfer_h:
        problems.append(f"{symbol} is not declared in bookmark-transfer.h")
if "NION_NETSCAPE_MAX_FOLDER_DEPTH" not in transfer:
    problems.append("the folder-depth bound is not enforced")
if "NION_MAX_BOOKMARK_TITLE_CHARS" not in transfer:
    problems.append("titles are not bounded")
if "NION_MAX_BOOKMARK_FOLDER_CHARS" not in transfer:
    problems.append("folder paths are not bounded")
if "entry->folder" not in transfer:
    problems.append("imported bookmarks do not keep a folder field")

# No SQLite, no subprocess: the roadmap rejected both, and either would turn a
# local file import into something that reads a browser's live database.
# Code-level symbols, not words: the module explains in a comment that it does
# not read places.sqlite, and a check that flags the explanation would force the
# explanation out of the file.
for banned in ("sqlite3_open", "sqlite3_", "g_spawn", "popen("):
    if banned in transfer:
        problems.append(f"the import path uses {banned}")

# The dialog must name the formats, or the feature exists and nobody finds it.
if "Firefox/Chrome" not in bmarks:
    problems.append("the import dialog still gives no hint that a bookmarks.html works")
if "*.html" not in bmarks or "*.htm" not in bmarks:
    problems.append("the import dialog does not show .html files")

# An import must be saved and the toolbar refreshed, or it vanishes on exit.
import_fn = re.search(r"nion_bookmarks_import_from\(.*?\n\}", bmarks, re.S)
if not import_fn:
    problems.append("bookmarks.c has no nion_bookmarks_import_from")
else:
    body = import_fn.group(0)
    for needed, why in [
        ("nion_save_bookmarks(", "an import is not saved, so it is lost when NiOn exits"),
        ("nion_update_bookmark_button(", "the toolbar state is not refreshed after an import"),
    ]:
        if needed not in body:
            problems.append(why)

if "'src/bookmark-transfer.c'" not in meson:
    problems.append("meson.build does not build src/bookmark-transfer.c")

if "bookmarks.html" not in readme:
    problems.append("README does not say how to bring bookmarks over from another browser")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: routed by content, one validator, bounded, reachable from the UI, documented")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/bookmark-transfer.c" "$SRC/bookmark-transfer.h" "$SRC/navigation.c" \
       "$SRC/navigation.h" "$SRC/util.c" "$SRC/util.h" "$SRC/types.h" "$dir/src/"
    python3 - "$dir/src/bookmark-transfer.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
import sys
path, expr = sys.argv[1], sys.argv[2]
old, new = expr.split("|||")
text = open(path, encoding="utf-8").read()
if old not in text:
    sys.exit(1)
open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))
PY
    build "$dir" "$dir/test" || { cat "$BUILD_DIR/cc.log" >&2; fail "mutation '$label' did not compile"; }
    if "$dir/test" "$FIXTURES" >"$dir/run.log" 2>&1; then
        cat "$dir/run.log" >&2
        fail "mutation '$label' survived: the harness does not catch it"
    fi
    pass "mutation caught: $label"
}

# The whole feature, absent.
mutate "Netscape files never detected" \
    '    return nion_ci_find(data, end, "<dl") != NULL &&|||    return FALSE &&'

# Routed to the parser but never reached from the function the UI calls.
mutate "read_file never routes to the Netscape parser" \
    '    if (nion_bookmarks_content_is_netscape(data, data_len)) {|||    if (FALSE) {'

# "AT&amp;T" staying as "AT&amp;T" in every imported title.
mutate "entities left undecoded" \
    '    gchar *decoded = nion_netscape_decode_entities(plain->str, plain->len);|||    gchar *decoded = g_strdup(plain->str);'

# Folder names dropped: every import becomes a flat list with no context.
mutate "folder path dropped" \
    '    for (guint i = 0; i < depth; i++) {
        if (!stack[i] || !*stack[i])
            continue;
        if (out->len > 0)
            g_string_append(out, " / ");
        g_string_append(out, stack[i]);
    }|||'

# Folder paths unbounded: one long folder name can produce a megabyte path.
mutate "folder not cut at the limit" \
    '        if (g_utf8_strlen(clean, -1) > NION_MAX_BOOKMARK_FOLDER_CHARS) {
            gchar *shortened = g_utf8_substring(clean, 0, NION_MAX_BOOKMARK_FOLDER_CHARS);
            g_free(clean);
            clean = shortened;
        }|||'

# Entries over the cap dropped silently, so the report claims a complete import.
mutate "entries over the cap not counted" \
    '                if (stats) {
                    stats->over_limit++;
                    stats->truncated = TRUE;
                }|||'

# No URI validation in the shared helper: a javascript: bookmark gets stored and
# later opened as a page.
mutate "URI validation dropped" \
    '    gboolean valid = strlen(uri) <= NION_MAX_SAVED_URI_BYTES &&
                     nion_validate_uri(uri, &message);|||    gboolean valid = TRUE;'

echo "NiOn NETSCAPE BOOKMARK IMPORT (v2.4.0 #1): PASS"
