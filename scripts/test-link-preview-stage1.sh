#!/usr/bin/env bash
# The hovered-link address in the bottom line (v2.4.1).
#
# Part 1 links the real src/link-preview.c and checks what reaches a label:
#        empty input shows nothing, ordinary text is unchanged, control
#        characters cannot break the line, and long or multibyte input is cut
#        without producing invalid UTF-8. Also under AddressSanitizer.
# Part 2 asserts the wiring a unit test cannot see: the label exists in the
#        window, is driven by a result (not a constant), is cleared when the tab
#        changes or a navigation starts, and the WebKit mouse-target signal
#        reaches it.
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
       "$ROOT/tests/link_preview_test.c" \
       "$dir/src/link-preview.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "link preview tests did not compile"; }
run_clean "link preview text" "$BUILD_DIR/t"
pass "display text rules, compiled from src/link-preview.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "link preview tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "link preview under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error rendering a hovered address (AddressSanitizer)"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/link-preview.c" "$SRC/link-preview.h"; then
    fail "src/link-preview.c or its header includes GTK/WebKit"
fi
for needle in soup_session g_resolver g_network curl http_get gtk_; do
    if grep -q "$needle" "$SRC/link-preview.c"; then
        fail "src/link-preview.c references ${needle}: the text must stay a pure computation"
    fi
done
pass "the text is a pure local computation (no GTK, no network)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" "$ROOT/README.md" <<'PY' || exit 1
import re
import sys

src, meson_path, readme_path = sys.argv[1:4]


def read(name):
    with open(f"{src}/{name}", encoding="utf-8") as handle:
        return handle.read()


meson = open(meson_path, encoding="utf-8").read()
readme = open(readme_path, encoding="utf-8").read()
types = read("types.h")
ui = read("ui.c")
ui_h = read("ui.h")
webview = read("webview.c")
webview_h = read("webview.h")
main_c = read("main.c")

problems = []

if "'src/link-preview.c'" not in meson:
    problems.append("meson.build does not list src/link-preview.c")

# The widget must exist and be placed in the window, not only declared.
if "GtkWidget *link_preview;" not in types:
    problems.append("NionApp has no link_preview widget")
if "app->link_preview = gtk_label_new" not in ui:
    problems.append("the link preview label is never created")
if "gtk_box_append(GTK_BOX(root), app->link_preview)" not in ui:
    problems.append("the link preview label is created but never placed in the window")
if 'gtk_widget_add_css_class(app->link_preview, "nion-link-preview")' not in ui:
    problems.append("the link preview label carries no style class")
if ".nion-link-preview {" not in ui:
    problems.append("missing CSS rule: .nion-link-preview {")

preview = re.search(r"void nion_update_link_preview\(NionApp \*app, const gchar \*uri\)(.*?)\n\}\n",
                    ui, re.S)
if not preview:
    problems.append("ui.c has no nion_update_link_preview body")
else:
    body = preview.group(1)
    if "nion_link_preview_text(uri)" not in body:
        problems.append("the update never asks for the display text")
    if not re.search(r"gtk_widget_set_visible\(app->link_preview,\s*text != NULL\)", body):
        problems.append("visibility is not driven by whether there is text to show")
    if not re.search(r"gtk_label_set_text\(GTK_LABEL\(app->link_preview\)", body):
        problems.append("the text is never placed in the label")
    if "g_free(text)" not in body:
        problems.append("the display text is leaked")
    if "link-preview visible=" not in body:
        problems.append("no debug line reports the hover state, so a window test cannot read it")

# The hint must be cleared when it no longer describes the page on screen.
switch = re.search(r"static void on_notebook_switch_page\(.*?\n\}\n", ui, re.S)
if not switch:
    problems.append("ui.c has no on_notebook_switch_page handler")
elif "nion_update_link_preview(app, NULL)" not in switch.group(0):
    problems.append("switching tabs leaves the previous tab's hover address on screen")

started = re.search(r"case WEBKIT_LOAD_STARTED:(.*?)\n    \}", webview, re.S)
if not started:
    problems.append("webview.c has no WEBKIT_LOAD_STARTED branch")
else:
    body = started.group(0)
    if "nion_link_preview(app, NULL)" not in body:
        problems.append("a navigation never clears the hover address")

# The WebKit signal has to reach the label, for the current tab only.
if "set_link_preview" not in webview_h:
    problems.append("NionWebviewCallbacks has no set_link_preview hook")
if "on_webview_mouse_target_changed" not in webview_h:
    problems.append("webview.h does not declare on_webview_mouse_target_changed")
if 'g_signal_connect(tab->web_view, "mouse-target-changed"' not in main_c:
    problems.append("main.c does not connect the mouse-target-changed signal")
if ".set_link_preview = nion_update_link_preview" not in main_c:
    problems.append("main.c never registers the link preview callback")
if "void nion_update_link_preview(NionApp *app, const gchar *uri);" not in ui_h:
    problems.append("ui.h does not declare nion_update_link_preview")

target = re.search(r"void on_webview_mouse_target_changed\(.*?\n\}\n", webview, re.S)
if not target:
    problems.append("webview.c has no on_webview_mouse_target_changed body")
else:
    body = target.group(0)
    if "webkit_hit_test_result_context_is_link(hit_test_result)" not in body:
        problems.append("the handler does not check whether the target is a link")
    if "webkit_hit_test_result_get_link_uri(hit_test_result)" not in body:
        problems.append("the handler never reads the link URI")
    if "tab != nion_current_tab(tab->app)" not in body:
        problems.append("a background tab can write the visible tab's hover address")
    if "nion_link_preview(tab->app, uri)" not in body:
        problems.append("the handler never passes the link URI to the preview")

if "hover" not in readme.lower() and "under the pointer" not in readme.lower():
    problems.append("README does not mention the hovered-link address")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: label built and placed, text from the shared rule, cleared on tab "
      "switch and navigation, fed by WebKit's mouse-target signal for the current tab")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/link-preview.c" "$SRC/link-preview.h" "$dir/src/"
    python3 - "$dir/src/link-preview.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

mutate "control characters reach the label" \
    '        if (g_unichar_iscntrl(c))|||        if (FALSE)'

mutate "surrounding whitespace is not trimmed" \
    '    g_strstrip(out->str);|||'

mutate "the length bound is off by one" \
    '    if (g_utf8_strlen(out->str, -1) > NION_LINK_PREVIEW_MAX_CHARS) {|||    if (g_utf8_strlen(out->str, -1) >= NION_LINK_PREVIEW_MAX_CHARS) {'

mutate "a truncated address loses its ellipsis" \
    '        g_string_append(out, "\xe2\x80\xa6"); /* U+2026 HORIZONTAL ELLIPSIS */|||'

mutate "empty input is shown instead of hidden" \
    '    if (!uri || !*uri)
        return NULL;|||    if (!uri || !*uri)
        return g_strdup("");'

mutate "invalid UTF-8 is not repaired" \
    '    gchar *valid = g_utf8_validate(uri, -1, NULL)
                       ? g_strdup(uri)
                       : g_utf8_make_valid(uri, -1);|||    gchar *valid = g_strdup(uri);'

echo "NiOn HOVERED LINK ADDRESS (v2.4.1): PASS"
