#!/usr/bin/env bash
# Reader typography controls (v2.4.0, #4).
#
# Part 1 links the real src/reader.c and checks the bounds, the theme
#         identifiers and the generated stylesheet (including that a caller who
#         skips sanitisation still cannot get 4000px text into WebKit).
# Part 1b repeats it under AddressSanitizer.
# Part 2 asserts the wiring: one attachment path, a menu that reaches the
#         actions, preferences that survive a restart, and documents that match.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists gtk4 || fail "gtk4 dev files missing"
pkg-config --exists webkitgtk-6.0 || fail "webkitgtk-6.0 dev files missing"

CFLAGS="$(pkg-config --cflags gtk4 webkitgtk-6.0)"
LIBS="$(pkg-config --libs gtk4 webkitgtk-6.0)"

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -Wno-unused-parameter -I"$dir/src" "$@" $CFLAGS \
       -o "$out" \
       "$ROOT/tests/reader_prefs_test.c" \
       "$dir/src/reader.c" \
       $LIBS 2>"$BUILD_DIR/cc.log"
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "reader tests did not compile"; }
run_clean "reader preferences" "$BUILD_DIR/t"
pass "bounds, theme identifiers and the generated stylesheet, compiled from src/reader.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "reader tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "reader preferences under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error building the reader sheet (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" <<'PY' || exit 1
import re
import sys

src = sys.argv[1]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
reader = read("reader.c")
reader_h = read("reader.h")
ui = read("ui.c")
ui_h = read("ui.h")
main_c = read("main.c")
settings = read("settings.c")
readme = open(f"{src}/../README.md", encoding="utf-8").read()

problems = []

# One attachment path: the toggle and a preference change must go through the
# same function, or a second path will drift (WebKit has no "is it attached").
set_enabled = re.search(r"void nion_reader_set_enabled\(.*?\n\}", reader, re.S)
if not set_enabled:
    problems.append("src/reader.c has no nion_reader_set_enabled")
else:
    body = set_enabled.group(0)
    for needed, why in [
        ("remove_all_style_sheets", "the old sheet is not removed before attaching"),
        ("nion_reader_prefs_from_app", "the sheet is built without the user's preferences"),
        ("nion_reader_css_with", "the sheet is not built through the shared builder"),
    ]:
        if needed not in body:
            problems.append(why)

refresh = re.search(r"void nion_reader_refresh\(.*?\n\}", reader, re.S)
if not refresh:
    problems.append("src/reader.c has no nion_reader_refresh")
else:
    body = refresh.group(0)
    if "nion_reader_set_enabled(tab, TRUE)" not in body:
        problems.append("refresh does not reuse the attachment path")
    if "!tab->reader_mode" not in body:
        problems.append("refresh could switch Reader on by itself")

# The three controls must exist, be registered, and be reachable from the menu.
actions = ["reader-font-larger", "reader-font-smaller",
           "reader-measure-wider", "reader-measure-narrower",
           "reader-theme-light", "reader-theme-dark", "reader-theme-sepia"]
for action in actions:
    if f'"{action}"' not in main_c:
        problems.append(f"action {action} is not registered, so its menu item is dead")
    if f'win.{action}' not in ui:
        problems.append(f"menu never points at win.{action}")
    fn = "action_" + action.replace("-", "_")
    if fn not in ui_h:
        problems.append(f"{fn} is not declared in ui.h")

# Every control must persist and re-render through the shared commit path.
commit = re.search(r"static void nion_reader_commit\(.*?\n\}", ui, re.S)
if not commit:
    problems.append("ui.c has no shared reader commit helper")
else:
    body = commit.group(0)
    for needed, why in [
        ("nion_save_preferences(app)", "a changed preference is not written to disk"),
        ("nion_reader_refresh(tab)", "a changed preference is not applied to the open page"),
        ("nion_set_status(app", "the user gets no feedback about the new value"),
    ]:
        if needed not in body:
            problems.append(why)

# Bounds live in one place and are applied both directions.
if "NION_READER_FONT_MIN_PX" not in reader_h or "NION_READER_FONT_MAX_PX" not in reader_h:
    problems.append("the font bounds are not declared in reader.h")
if "NION_READER_MEASURE_MAX_EM" not in reader_h:
    problems.append("the column bound is not declared in reader.h")
load = re.search(r"void nion_load_preferences\(.*?\n\}", settings, re.S)
if not load or "nion_reader_prefs_sanitize" not in load.group(0):
    problems.append("preferences are read from disk without the bounds check")
save = re.search(r"void nion_save_preferences\(.*?\n\}", settings, re.S)
if not save:
    problems.append("settings.c has no public nion_save_preferences")
else:
    body = save.group(0)
    for key in ('"Reader"', '"font-px"', '"measure-em"', '"theme"'):
        if key not in body:
            problems.append(f"preferences do not persist {key}")
    if "nion_reader_prefs_from_app" not in body:
        problems.append("the saved values are not put through the same sanitiser")

# Private windows keep everything in memory; the save path must refuse.
if "app->is_private" not in save.group(0):
    problems.append("a Private Window would write reader preferences to disk")

if "Reader Text" not in readme:
    problems.append("README does not mention the Reader Text menu")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: one attachment path, live menu, persisted bounds, documents that match")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/reader.c" "$SRC/reader.h" "$SRC/types.h" "$dir/src/"
    python3 - "$dir/src/reader.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# No bounds at all: a hand-edited preferences file would reach the page.
mutate "font bound dropped" \
    '    if (prefs->font_px < NION_READER_FONT_MIN_PX ||
        prefs->font_px > NION_READER_FONT_MAX_PX)
        prefs->font_px = NION_READER_FONT_DEFAULT_PX;|||'

mutate "column bound dropped" \
    '    if (prefs->measure_em < NION_READER_MEASURE_MIN_EM ||
        prefs->measure_em > NION_READER_MEASURE_MAX_EM)
        prefs->measure_em = NION_READER_MEASURE_DEFAULT_EM;|||'

# Sanitising the app snapshot only, not the stylesheet builder: every caller but
# one would be safe, which is the kind of half-guard that survives review.
mutate "stylesheet trusts its caller" \
    '    } else {
        nion_reader_prefs_defaults(&p);
    }
    nion_reader_prefs_sanitize(&p);|||    } else {
        nion_reader_prefs_defaults(&p);
    }'

# The theme is the visible part of the feature; ignoring it would still compile.
mutate "theme palette ignored" \
    '    const NionReaderPalette *pal = &palettes[p.theme];|||    const NionReaderPalette *pal = &palettes[NION_READER_THEME_LIGHT];'

# The column width never reaching the sheet.
mutate "measure not written to the sheet" \
    '        "    max-width: %dem !important;\n"|||        "    max-width: %dpx !important;\n"'

# A theme identifier that accepts anything is the injection path that the enum
# exists to close.
mutate "theme parser accepts unknown ids" \
    '    for (gsize i = 0; i < G_N_ELEMENTS(palettes); i++) {
        if (g_strcmp0(id, palettes[i].id) == 0) {
            if (out)
                *out = (NionReaderTheme)i;
            return TRUE;
        }
    }
    return FALSE;|||    if (out)
        *out = NION_READER_THEME_DARK;
    return TRUE;'

echo "NiOn READER TYPOGRAPHY (v2.4.0 #4): PASS"
