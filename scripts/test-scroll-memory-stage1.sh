#!/usr/bin/env bash
# Remember where you were in a tab (v2.4.0, #2).
#
# Part 1 links the real src/scroll.c and checks the decisions: the address rule,
#         the bounds, the generated script and what a page is allowed to answer.
# Part 1b repeats it under AddressSanitizer.
# Part 2 asserts the wiring: the measurement is debounced, a saved position is
#         written only next to the address it belongs to, it is applied once at
#         FINISHED and only to a page that loaded, and the tab frees its state.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists glib-2.0 || fail "glib dev files missing"
GLIB_CFLAGS="$(pkg-config --cflags glib-2.0)"
GLIB_LIBS="$(pkg-config --libs glib-2.0)"

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/scroll_test.c" \
       "$dir/src/scroll.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "scroll tests did not compile"; }
run_clean "scroll memory" "$BUILD_DIR/t"
pass "address rule, bounds, generated script and answer parsing, compiled from src/scroll.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "scroll tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "scroll memory under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error deciding a position (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" <<'PY' || exit 1
import re
import sys

src = sys.argv[1]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
webview = read("webview.c")
session = read("session.c")
main_c = read("main.c")
tabs = read("tabs.c")
types = read("types.h")
readme = open(f"{src}/../README.md", encoding="utf-8").read()

problems = []

# One place applies a saved position, and only after a successful load.
finished = re.search(r"case WEBKIT_LOAD_FINISHED:(.*?)break;", webview, re.S)
if not finished:
    problems.append("webview.c has no WEBKIT_LOAD_FINISHED branch")
else:
    body = finished.group(1)
    if "nion_scroll_restore_if_pending" not in body:
        problems.append("a restored tab is never scrolled back")
    if "!tab->load_failed && !tab->error_page && !tab->home_page" not in body:
        problems.append("a failed load or the home page could be scrolled to a saved offset")

if webview.count("nion_scroll_restore_script(") != 1:
    problems.append("the restore script is built in %d places; there must be one"
                    % webview.count("nion_scroll_restore_script("))

# The measurement must be debounced, not run on every scroll event.
#
# The signature is not cosmetic: GtkEventControllerScroll::scroll is a gboolean
# signal. A void handler leaves the return register undefined and GTK reads it as
# TRUE (claimed) often enough that the page never scrolls - the 2.4.0 regression.
scroll_cb = re.search(r"gboolean on_webview_scroll\(.*?\n\}", webview, re.S)
if not scroll_cb:
    problems.append("webview.c has no gboolean on_webview_scroll (a void handler "
                    "reads back garbage and can claim the scroll event)")
else:
    body = scroll_cb.group(0)
    if "g_timeout_add(NION_SCROLL_SAVE_DELAY_MS" not in body:
        problems.append("the position is measured on every scroll event instead of on a delay")
    if "g_source_remove(tab->scroll_probe_id)" not in body:
        problems.append("an older pending measurement is not cancelled")
    if "return FALSE;" not in body:
        problems.append("on_webview_scroll never returns FALSE, so GTK may treat the event as claimed")
    if "return TRUE" in body:
        problems.append("on_webview_scroll claims a scroll event; WebKit must receive it")

if "gboolean on_webview_scroll(" not in read("webview.h"):
    problems.append("webview.h does not declare on_webview_scroll as gboolean")

if "on_webview_scroll" not in main_c or "gtk_event_controller_scroll_new" not in main_c:
    problems.append("no scroll controller is attached, so nothing is ever measured")

# A position is written only next to the address it was measured on.
save = re.search(r"void nion_save_session\(.*?g_key_file_free", session, re.S)
if not save:
    problems.append("session.c has no nion_save_session")
else:
    body = save.group(0)
    if '"scroll-y"' not in body:
        problems.append("the scroll position is never written to the session file")
    if "g_strcmp0(tab->scroll_uri, uri) == 0" not in body:
        problems.append("a stale position could be paired with a new address")
    if "tab->scroll_y > 0" not in body:
        problems.append("position zero is written as if it were a memory")

restore = re.search(r"gboolean nion_restore_saved_session\(.*?\n\}", session, re.S)
if not restore:
    problems.append("session.c has no nion_restore_saved_session")
else:
    body = restore.group(0)
    if '"scroll-y"' not in body:
        problems.append("the scroll position is never read back")
    if "nion_scroll_clamp" not in body:
        problems.append("a corrupt number from the session file is trusted")
    if "restore_scroll_uri" not in body:
        problems.append("the restored position is not tied to its address")

# Tab state has to be released, and a pending measurement must not outlive the tab.
for field in ("scroll_uri", "restore_scroll_uri", "restore_scroll_y", "scroll_probe_id"):
    if field not in types:
        problems.append(f"NionTab has no {field}")
for field in ("tab->scroll_uri", "tab->restore_scroll_uri"):
    if f"g_clear_pointer(&{field}, g_free)" not in tabs:
        problems.append(f"{field} is never freed")
if "g_source_remove(tab->scroll_probe_id)" not in tabs:
    problems.append("a pending measurement survives a closed tab")

if "scroll" not in readme.lower():
    problems.append("README does not mention that the position is remembered")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: measured on a delay, paired with its address, applied once after a real load")
PY

# ---------------------------------------------------------------- part 2b
# The signature as the compiler sees it: GtkEventControllerScroll::scroll is a
# gboolean signal, so the handler's address must be assignable to a
# gboolean-returning function pointer. With `void on_webview_scroll` this fails
# under -Werror=incompatible-pointer-types; the -fsyntax-only probe links nothing.
if pkg-config --exists gtk4 webkitgtk-6.0; then
    cat > "$BUILD_DIR/sigprobe.c" <<'C'
#include "types.h"
#include "webview.h"
gboolean (*nion_scroll_probe_signature)(GtkEventControllerScroll *, gdouble, gdouble,
                                         gpointer) = on_webview_scroll;
C
    if cc -std=c11 -fsyntax-only -Werror=incompatible-pointer-types \
          -I"$SRC" $(pkg-config --cflags gtk4 webkitgtk-6.0) \
          "$BUILD_DIR/sigprobe.c" 2>"$BUILD_DIR/sig.log"; then
        pass "on_webview_scroll has the gboolean signature the scroll signal expects"
    else
        cat "$BUILD_DIR/sig.log" >&2
        fail "on_webview_scroll is not a gboolean handler: the scroll signal would claim every wheel event"
    fi
else
    echo "SKIP: gtk4/webkitgtk-6.0 headers missing; the signature probe did not run"
fi

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/scroll.c" "$SRC/scroll.h" "$dir/src/"
    python3 - "$dir/src/scroll.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# The address rule, which is the whole reason this feature is not a one-liner.
mutate "position applied to any address" \
    '    if (strcmp(saved_uri, current_uri) != 0)
        return FALSE;|||'

mutate "bounds removed" \
    '    if (y < 0)
        return 0;
    if (y > NION_SCROLL_MAX_Y)
        return NION_SCROLL_MAX_Y;
    return y;|||    return y;'

# The clamp inside the script is a second bound; the first one is in C.
mutate "script sends an unbounded position" \
    '        bounded);|||        y);'

# A trailing "12px" is not a position; without this check it becomes 12.
mutate "trailing garbage accepted" \
    '    while (end && *end && g_ascii_isspace(*end))
        end++;
    if (end && *end)
        return -1;|||'

# Position zero: NOT in this list, deliberately.
#
# Two mutations were tried and both survived — correctly. Zero is refused twice,
# once by the `saved_y <= 0` fast path and once by `y <= 0` after the clamp, so
# removing either one leaves the behaviour unchanged. A mutation that cannot fail
# says nothing about the code, and listing it as "caught" would be a number
# without meaning. The behaviour itself is still asserted in part 1 ("zero
# position" and "negative position"), so a future change that removes BOTH guards
# fails the harness even though no single mutation could show it.

mutate "infinity accepted" \
    "    if (!g_ascii_isdigit(*text) && *text != '-')
        return -1;|||"

echo "NiOn SCROLL POSITION MEMORY (v2.4.0 #2): PASS"
