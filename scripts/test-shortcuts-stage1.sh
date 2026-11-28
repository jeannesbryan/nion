#!/usr/bin/env bash
# Keyboard shortcut reference (v2.3.12).
#
# Part 1 compares the table against src/main.c, which is where accelerators are
#         actually registered. Both directions matter: a row for an unbound
#         action advertises a key that does nothing, and a missing row hides a
#         key that does work.
# Part 2 checks that F1 really opens the window.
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
GLIB_CFLAGS=$(pkg-config --cflags glib-2.0)
GLIB_LIBS=$(pkg-config --libs glib-2.0)

build() {
    local dir="$1" out="$2"
    shift 2
    cc -std=c11 -O1 -Wall -Wextra -I"$dir/src" "$@" $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/shortcuts_test.c" \
       "$dir/src/shortcuts.c" \
       $GLIB_LIBS 2>"$BUILD_DIR/cc.log"
}

# ---------------------------------------------------------------- part 1
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "shortcut tests did not compile"; }
"$BUILD_DIR/t" "$SRC/main.c" >"$BUILD_DIR/run.log" 2>&1
rc=$?
cat "$BUILD_DIR/run.log"
[[ $rc -eq 0 ]] || fail "the shortcut table does not match src/main.c"
grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || fail "the test did not report a clean run"
pass "the reference is complete and invents nothing"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "shortcut tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" "$BUILD_DIR/t_asan" "$SRC/main.c" >"$BUILD_DIR/asan.log" 2>&1
rc=$?
cat "$BUILD_DIR/asan.log"
[[ $rc -eq 0 ]] || fail "the shortcut test reported a finding under AddressSanitizer"
pass "no memory error while checking the table (AddressSanitizer)"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/shortcuts.c" "$SRC/shortcuts.h"; then
    fail "the shortcut table includes GTK, so it cannot be checked headless"
fi
pass "the shortcut table has no GTK dependency"

# ---------------------------------------------------------------- part 2
# The window must exist and must be reachable from the keyboard. This runs a real
# NiOn with a fake Tor, because a feature nobody can open is not a feature.
if command -v xdotool >/dev/null 2>&1 && [[ -n "${DISPLAY:-}" ]]; then
    UI_DIR="$BUILD_DIR/ui"
    mkdir -p "$UI_DIR/data/nion" "$UI_DIR/config/nion" "$UI_DIR/cache"
    cat > "$UI_DIR/faketor.sh" <<'FAKE'
#!/bin/sh
echo "Bootstrapped 100% (done): Done"
while :; do sleep 1; done
FAKE
    chmod +x "$UI_DIR/faketor.sh"

    UI_PID=""
    ui_stop() {
        [[ -n "$UI_PID" ]] && kill "$UI_PID" 2>/dev/null
        wait "$UI_PID" 2>/dev/null
        UI_PID=""
    }
    trap 'ui_stop; rm -rf "$BUILD_DIR"' EXIT

    XDG_DATA_HOME="$UI_DIR/data" XDG_CONFIG_HOME="$UI_DIR/config" \
    XDG_CACHE_HOME="$UI_DIR/cache" NION_TAB_DEBUG=1 \
    NION_TOR_BINARY="$UI_DIR/faketor.sh" \
        "$ROOT/build/nion" >"$UI_DIR/ui.log" 2>&1 &
    UI_PID=$!

    UI_WIN=""
    for _ in $(seq 1 60); do
        sleep 0.5
        UI_WIN=$(xdotool search --pid "$UI_PID" --onlyvisible 2>/dev/null | tail -1)
        [[ -n "$UI_WIN" ]] && break
    done
    [[ -n "$UI_WIN" ]] || { ui_stop; fail "NiOn never opened a window, so the shortcut window cannot be checked"; }

    xdotool windowactivate "$UI_WIN" 2>/dev/null
    xdotool windowraise "$UI_WIN" 2>/dev/null
    sleep 1
    xdotool key --clearmodifiers F1

    line=""
    for _ in $(seq 1 60); do
        sleep 0.25
        line=$(grep 'shortcuts-window' "$UI_DIR/ui.log" 2>/dev/null | tail -1)
        [[ -n "$line" ]] && break
    done
    if [[ -z "$line" ]]; then
        ui_stop
        fail "F1 did not open the shortcut window"
    fi
    # 27 actions carry an accelerator today; the number is asserted as a floor so
    # that adding a shortcut does not break the test, while a window that silently
    # drops rows does.
    rows=$(printf '%s' "$line" | sed -n 's/.*rows=\([0-9]*\).*/\1/p')
    [[ -n "$rows" ]] && (( rows >= 27 )) || {
        ui_stop; fail "the window drew ${rows:-no} rows, fewer than the actions bound: $line"; }
    pass "F1 opens the reference with ${rows} rows"
    ui_stop
else
    pass "window check skipped (no xdotool or no DISPLAY)"
fi

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" old="$2" new="$3"
    local dir="$BUILD_DIR/mut-$(echo "$label" | tr ' %' '--')"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/shortcuts.c" "$ROOT/src/shortcuts.h" "$dir/src/"
    python3 - "$dir/src/shortcuts.c" "$old" "$new" <<'PY' || { fail "mutation '$label' could not be applied"; }
import sys
path, old, new = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(path, encoding="utf-8").read()
if old not in text:
    sys.exit(1)
open(path, "w", encoding="utf-8").write(text.replace(old, new, 1))
PY
    build "$dir" "$dir/test" || fail "mutation '$label' did not compile"
    if "$dir/test" "$SRC/main.c" >"$dir/run.log" 2>&1; then
        cat "$dir/run.log" >&2
        fail "mutation '$label' survived: the harness does not catch it"
    fi
    pass "mutation caught: $label"
}

# Advertising a key that does nothing.
mutate "row for an unbound action" \
    '{ "win.new-tab",           "Open a new tab",                    "Tabs" },' \
    '{ "win.does-not-exist",    "Open a new tab",                    "Tabs" },'

# Hiding a key that does work.
mutate "bound action left out" \
    '    { "win.free-memory",       "Suspend every background tab now",  "Data and privacy" },
' \
    ''

# The 2.3.9 lesson, before it can come back.
mutate "keystroke spelled out in a title" \
    '"Open a new tab",' \
    '"Open a new tab (Ctrl+T)",'

# A row filed under a heading the window never draws would vanish silently.
mutate "row in an unknown section" \
    '{ "win.fullscreen",        "Toggle full screen",                "Window" },' \
    '{ "win.fullscreen",        "Toggle full screen",                "Nowhere" },'

echo "NiOn SHORTCUTS (v2.3.12): PASS"
