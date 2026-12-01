#!/usr/bin/env bash
# The visible IDN / homograph banner (v2.3.14, finding 4 of the 2.3.7 visual test).
#
# Part 1 runs the real wording rules: tests/idn_banner_test.c is linked against
# src/idn-banner.c AND src/idn-guard.c from the production tree, so the verdicts
# in the tests come from the real detector, not from hand-written structs.
#
# Part 2 asserts the wiring a unit test cannot see: the sentence must reach a
# widget in the window, its visibility must come from the sentence (not from a
# constant), and the banner must be cleared before every early return so a stale
# warning cannot outlive the address that caused it.
#
# Part 3 drives the real window and reads the log line, because a hidden label is
# not observable from outside the process.
#
# Part 4 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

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
    cc -std=c11 -O1 -Wall -Wextra -g -fsanitize=address \
       -I"$dir/src" \
       "$@" \
       $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/idn_banner_test.c" \
       "$dir/src/idn-banner.c" \
       "$dir/src/idn-guard.c" \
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
build "$ROOT" "$BUILD_DIR/banner_test" || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "banner tests did not compile"
}
run_clean "banner wording" "$BUILD_DIR/banner_test"
pass "wording rules, compiled from src/idn-banner.c with AddressSanitizer"

# The sentence is composed from the verdict; it must never reach for the network
# and must never drag the widget layer in.
if grep -qE '#include\s*<(gtk|webkit)' "$SRC/idn-banner.c" "$SRC/idn-banner.h"; then
    fail "src/idn-banner.c or its header includes GTK/WebKit"
fi
for needle in soup_session g_resolver g_network curl http_get gtk_; do
    if grep -q "$needle" "$SRC/idn-banner.c"; then
        fail "src/idn-banner.c references ${needle}: the wording must stay a pure computation"
    fi
done
pass "the wording is a pure local computation (no GTK, no network)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import os
import re
import sys

src = sys.argv[1]
meson = open(sys.argv[2], encoding="utf-8").read()


def read(name):
    with open(os.path.join(src, name), encoding="utf-8") as handle:
        return handle.read()


types = read("types.h")
ui = read("ui.c")
guard = read("idn-guard.h")

problems = []

if "'src/idn-banner.c'" not in meson:
    problems.append("meson.build does not list src/idn-banner.c")

# The widget has to exist and be part of the window, not only a field.
if "GtkWidget *idn_banner;" not in types:
    problems.append("NionApp has no idn_banner widget")
if "app->idn_banner = gtk_label_new" not in ui:
    problems.append("the banner label is never created")
if "gtk_box_append(GTK_BOX(root), app->idn_banner)" not in ui:
    problems.append("the banner is created but never placed in the window")

notice = re.search(r"void nion_update_idn_notice\(NionApp \*app\)(.*?)\n\}\n", ui, re.S)
if not notice:
    problems.append("ui.c has no nion_update_idn_notice body")
else:
    body = notice.group(1)

    if "nion_idn_banner_text" not in body:
        problems.append("the notice never asks for the banner sentence")

    # Visibility must be driven by the returned sentence. A constant here would
    # leave the banner on screen for a plain host, or never show it at all.
    if not re.search(r"gtk_widget_set_visible\(app->idn_banner,\s*banner != NULL\)", body):
        problems.append("banner visibility is not driven by whether a sentence exists")

    # The sentence must not be freed while the widget is still pointing at it.
    if not re.search(r"gtk_label_set_text\(GTK_LABEL\(app->idn_banner\)", body):
        problems.append("the banner text is never placed in the label")
    if "g_free(banner)" not in body:
        problems.append("the banner sentence is leaked")

    # Clearing must happen before the update can bail out, otherwise a warning
    # stays on screen while the address bar describes a different site.
    #
    # The distinction that matters: a guard clause at the top of the function is
    # legal, because nothing has been touched yet and there may be no widget to
    # clear. What is not legal is a return that leaves stale text behind, so the
    # rule is stated precisely: every return that comes before the clear must
    # also come before the first state change.
    clear_all = re.search(r"gtk_widget_set_visible\(app->idn_banner, FALSE\)", body)
    first_mutation = re.search(r"gtk_widget_remove_css_class\(app->address", body)
    if not clear_all:
        problems.append("the banner is never cleared at the top of the update")
    elif not first_mutation:
        problems.append("the address bar marks are never cleared, so the banner has no reset next to it")
    else:
        for early in re.finditer(r"\n\s+return;", body):
            if early.start() > clear_all.start():
                break          # after the clear: nothing stale to leave behind
            if early.start() > first_mutation.start():
                problems.append(
                    "a return between the first state change and the banner clear "
                    "leaves a stale warning on screen")
                break

    # The old marks must not be the only signal: that was finding 4.
    if "nion-idn-suspicious" not in body:
        problems.append("the address bar border was dropped instead of kept alongside the banner")

# The class names the CSS styles must exist, or the banner is unstyled text.
for css in (".nion-idn-banner {", ".nion-idn-banner-suspicious {", ".nion-idn-banner-info {"):
    if css not in ui:
        problems.append("missing CSS rule: " + css)

# A measurement line, so the window test can read the state.
if "banner=" not in ui:
    problems.append("no debug line reports the banner, so the window test cannot measure it")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print("PASS: banner wiring (widget built and placed, text from the shared verdict, "
      "visibility driven by the sentence, cleared before early returns, styled)")
PY

# ---------------------------------------------------------------- part 3
if [[ -x "$ROOT/build/nion" ]] && command -v xdotool >/dev/null 2>&1 \
   && [[ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]]; then
    UI_TMP="$BUILD_DIR/ui"
    mkdir -p "$UI_TMP"
    UI_LOG="$UI_TMP/nion.log"
    UI_PID=""

    FAKE_TOR="$UI_TMP/fake-tor.sh"
    {
        echo '#!/bin/sh'
        echo 'echo "Bootstrapped 100% (done): Done"'
        echo 'while :; do sleep 1; done'
    } > "$FAKE_TOR"
    chmod +x "$FAKE_TOR"

    ui_stop() {
        if [[ -n "$UI_PID" ]] && kill -0 "$UI_PID" 2>/dev/null; then
            kill -KILL "$UI_PID" 2>/dev/null || true
            wait "$UI_PID" 2>/dev/null || true
        fi
        UI_PID=""
    }

    ui_seed() {
        local uri="$1"
        export XDG_DATA_HOME="$UI_TMP/data" XDG_CONFIG_HOME="$UI_TMP/config" \
               XDG_CACHE_HOME="$UI_TMP/cache"
        rm -rf "$XDG_DATA_HOME" "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME"
        mkdir -p "$XDG_DATA_HOME/nion" "$XDG_CONFIG_HOME/nion" "$XDG_CACHE_HOME/nion"
        printf '[General]\nrestore-session=true\n' > "$XDG_CONFIG_HOME/nion/preferences.ini"
        {
            echo "[Session]"
            echo "format=1"
            echo "nion-version=2.3.14"
            echo "tab-count=1"
            echo "active-tab=0"
            echo "clean-shutdown=true"
            echo
            echo "[Tab-0]"
            echo "home=false"
            echo "muted=false"
            echo "pinned=false"
            echo "uri=$uri"
        } > "$XDG_DATA_HOME/nion/session.ini"
    }

    ui_launch() {
        local uri="$1"
        ui_seed "$uri"
        NION_TAB_DEBUG=1 NION_TOR_BINARY="$FAKE_TOR" "$ROOT/build/nion" >"$UI_LOG" 2>&1 &
        UI_PID=$!
        local wid=""
        for _ in $(seq 1 100); do
            wid=$(xdotool search --pid "$UI_PID" --onlyvisible 2>/dev/null | tail -1 || true)
            [[ -n "$wid" ]] && break
            sleep 0.25
        done
        [[ -n "$wid" ]] || { cat "$UI_LOG" >&2; ui_stop; fail "NiOn never mapped a window"; }
        xdotool windowactivate --sync "$wid" 2>/dev/null || true
        sleep 2
    }

    # Direction one: an ordinary ASCII host must have no banner at all, or every
    # page would carry a warning and the warning would stop meaning anything.
    ui_launch "https://example.com/"
    plain=$(grep 'idn-notice ' "$UI_LOG" 2>/dev/null | grep 'host=example.com' | tail -1 || true)
    [[ -n "$plain" ]] || { cat "$UI_LOG" >&2; ui_stop; fail "the address bar was never inspected"; }
    [[ "$plain" == *"banner=(hidden)"* ]] || { ui_stop; fail "a plain host still shows a banner: $plain"; }
    pass "an ordinary ASCII host shows no banner"
    ui_stop

    # Direction two: the imitation must put a sentence on screen, and that
    # sentence must name the form that is actually resolved.
    ui_launch $'https://\u0430pple.com/'
    hostile=""
    for _ in $(seq 1 80); do
        hostile=$(grep 'idn-notice ' "$UI_LOG" | grep 'risk=2' | grep 'banner=This name is not what it looks like' | tail -1 || true)
        [[ -n "$hostile" ]] && break
        sleep 0.25
    done
    [[ -n "$hostile" ]] || {
        grep 'idn-notice ' "$UI_LOG" | tail -5 >&2
        ui_stop
        fail "the homograph did not put a readable sentence on screen"
    }
    [[ "$hostile" == *"resolves to xn--pple-43d.com"* ]] || {
        ui_stop
        fail "the sentence does not name the resolved form: $hostile"
    }
    pass "a Cyrillic homograph puts a sentence on screen naming xn--pple-43d.com"

    # Only criticals from NiOn's own widgets count; the AMD driver emits a Vulkan
    # complaint about /dev/dri on this machine that has nothing to do with this.
    criticals=$(grep 'CRITICAL' "$UI_LOG" 2>/dev/null | grep -v 'Vulkan\|radv\|/dev/dri' || true)
    ui_stop
    [[ -z "$criticals" ]] || {
        printf '%s\n' "$criticals" | head -3 >&2
        fail "NiOn's widgets reported a critical while the banner was on screen"
    }
    pass "no widget criticals while the banner is displayed"
else
    echo "SKIP: the window test needs build/nion, xdotool and a display"
fi

# ---------------------------------------------------------------- part 4
mutate() {
    local label="$1" expr="$2"
    local dir="$BUILD_DIR/mut-$((++MUT_N))"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/idn-banner.c" "$ROOT/src/idn-banner.h" \
       "$ROOT/src/idn-guard.c" "$ROOT/src/idn-guard.h" "$dir/src/"
    python3 - "$dir/src/idn-banner.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

MUT_N=0

# The sentence is the whole point: hiding it again is finding 4 all over.
mutate "the suspicious sentence is never shown" \
    'if (verdict->risk == NION_IDN_SUSPICIOUS) {|||if (verdict->risk == NION_IDN_SUSPICIOUS) { return NULL;'

# A sentence that does not say where the name goes is a feeling, not a fact.
mutate "the sentence stops naming the resolved form" \
    'unicode, scripts, ascii);|||unicode, scripts, "somewhere else");'

# Crying wolf: a banner on ordinary hosts is a banner nobody reads.
mutate "a plain host gets a banner too" \
    'if (!verdict || verdict->risk == NION_IDN_SAFE)
        return NULL;|||if (!verdict)
        return NULL;'

# Printing the same name twice reads as a bug and hides the second form.
mutate "both forms printed when they are identical" \
    '(*ascii && *unicode && g_strcmp0(*ascii, *unicode) == 0)|||(FALSE)'

# NiOn compared strings; it did not investigate the site.
mutate "the sentence accuses the site" \
    '"This name is not what it looks like: %s is written with %s in "|||"This name is phishing: %s is written with %s in "'

echo "NiOn IDN / HOMOGRAPH BANNER (v2.3.14): PASS"
