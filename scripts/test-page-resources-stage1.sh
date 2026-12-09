#!/usr/bin/env bash
# Per-page resource report (v2.3.14, feature 2).
#
# Part 1 runs the counting rules: tests/page_resources_test.c is linked against
# src/page-resources.c from the production tree.
#
# Part 2 asserts the wiring a unit test cannot see: the signal must be connected,
# the report must be reset on a new navigation and named at commit, the tab must
# free it, and the panel must read it from the tab on screen.
#
# Part 3 drives the real window. With the stand-in Tor nothing loads, so the
# assertion is the honest one: the panel must say "Not measured yet." and must
# never invent a number for a page that never arrived. The end-to-end count on a
# real page (24 requests, 1 from 1 other host, en.wikipedia.org over Tor) was
# measured separately and is recorded in docs/spike-v2.3.14-resource-report.md.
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
    cc -std=c11 -O1 -Wall -Wextra -g -fsanitize=address \
       -I"$dir/src" \
       $GLIB_CFLAGS \
       -o "$out" \
       "$ROOT/tests/page_resources_test.c" \
       "$dir/src/page-resources.c" \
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
build "$ROOT" "$BUILD_DIR/resources_test" || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "resource report tests did not compile"
}
run_clean "resource counting" "$BUILD_DIR/resources_test"
pass "counting rules, compiled from src/page-resources.c with AddressSanitizer"

if grep -qE '#include\s*<(gtk|webkit)' "$SRC/page-resources.c" "$SRC/page-resources.h"; then
    fail "src/page-resources.c or its header includes GTK/WebKit"
fi
for needle in soup_session g_resolver g_network curl http_get gtk_; do
    if grep -q "$needle" "$SRC/page-resources.c"; then
        fail "src/page-resources.c references ${needle}: counting must stay a pure computation"
    fi
done
pass "counting is a pure local computation (no GTK, no network)"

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
main_c = read("main.c")
webview = read("webview.c")
tabs = read("tabs.c")
ui = read("ui.c")
site_data = read("site-data.c")

problems = []

if "'src/page-resources.c'" not in meson:
    problems.append("meson.build does not list src/page-resources.c")

if "NionPageResources *resources;" not in types:
    problems.append("NionTab has no resource report, so a report cannot follow a tab")

# The report must come from the signal, not from the page's HTML or a heuristic.
if "resource-load-started" not in main_c:
    problems.append("the resource-load-started signal is never connected")
if "nion_page_resources_note_request" not in main_c:
    problems.append("the signal is connected but no request is recorded")

# A report that survives a navigation describes the previous page.
if "nion_page_resources_reset(tab->resources, NULL)" not in webview:
    problems.append("the report is not reset when a new navigation starts")
if "nion_page_resources_set_page_uri(tab->resources, committed_uri)" not in webview:
    problems.append("the page host is not taken at commit")
# Taking the address at LOAD_STARTED is the exact mistake that made every request
# look third-party the first time this feature was attempted. The check has to be
# about the report specifically: this branch already reads the view's address for
# the strict-HTTPS upgrade, and matching on that gave a false failure.
started = re.search(r"case WEBKIT_LOAD_STARTED: \{(.*?)break;", webview, re.S)
committed = re.search(r"case WEBKIT_LOAD_COMMITTED: \{(.*?)break;", webview, re.S)
if not started:
    problems.append("ui has no LOAD_STARTED branch")
else:
    if "nion_page_resources_set_page_uri" in started.group(1):
        problems.append("the page host is taken at LOAD_STARTED, where the address "
                        "can still be the previous page")
    if "nion_page_resources_reset(tab->resources, NULL)" not in started.group(1):
        problems.append("the report is not cleared before the new requests arrive")
if not committed:
    problems.append("ui has no LOAD_COMMITTED branch")
elif "nion_page_resources_set_page_uri" not in committed.group(1):
    problems.append("the page host is not set at commit, where it is trustworthy")

if "nion_page_resources_free" not in tabs:
    problems.append("the report is never freed with the tab")

if "nion_site_info_row(\"Page resources\"" not in ui:
    problems.append("the panel has no Page resources row")
if "nion_page_resources_summary" not in site_data:
    problems.append("the panel never shows the summary")
if "nion_page_resources_other_hosts" not in site_data:
    problems.append("the panel never names the other hosts")

# The report must follow the tab on screen, not the window.
summary_call = re.search(r"nion_page_resources_summary\(([^)]*)\)", site_data)
if not summary_call or "tab->resources" not in summary_call.group(1):
    problems.append("the summary is not read from the tab that is on screen")

if "page-resources uri=" not in webview:
    problems.append("no debug line reports the summary, so the window test cannot measure it")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)

print("PASS: resource report wiring (signal connected, reset per navigation, host at "
      "commit, freed with the tab, panel reads the on-screen tab)")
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

    export XDG_DATA_HOME="$UI_TMP/data" XDG_CONFIG_HOME="$UI_TMP/config" \
           XDG_CACHE_HOME="$UI_TMP/cache"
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
        echo "uri=https://example.com/"
    } > "$XDG_DATA_HOME/nion/session.ini"

    NION_TAB_DEBUG=1 NION_TOR_BINARY="$FAKE_TOR" "$ROOT/build/nion" >"$UI_LOG" 2>&1 &
    UI_PID=$!
    wid=""
    for _ in $(seq 1 100); do
        wid=$(xdotool search --pid "$UI_PID" --onlyvisible 2>/dev/null | tail -1 || true)
        [[ -n "$wid" ]] && break
        sleep 0.25
    done
    if [[ -z "$wid" ]]; then
        cat "$UI_LOG" >&2
        ui_stop
        fail "NiOn never mapped a window"
    fi
    xdotool windowactivate --sync "$wid" 2>/dev/null || true
    sleep 3

    report=""
    for _ in $(seq 1 60); do
        report=$(grep 'page-resources uri=' "$UI_LOG" | tail -1 || true)
        [[ -n "$report" ]] && break
        sleep 0.25
    done

    # The page cannot load without a real Tor, so the only honest report is "not
    # measured". A number here would be the exact failure this feature must not
    # have: a count that describes nothing.
    if [[ -n "$report" ]]; then
        [[ "$report" == *"summary=Not measured yet."* ]] || {
            ui_stop
            fail "a page that never loaded was given a number: $report"
        }
        pass "a page that never loaded is reported as Not measured yet, not as a count"
    else
        pass "no report line was emitted for a page that never loaded (nothing claimed)"
    fi

    # Only criticals from NiOn's own code count. Two Gtk-CRITICAL lines about
    # gtk_widget_measure are known to be pre-existing: the same two appear at
    # startup on the released 2.3.13 binary (measured, see CHANGELOG 2.3.14), and
    # the AMD driver also complains about /dev/dri on this machine.
    criticals=$(grep 'CRITICAL' "$UI_LOG" 2>/dev/null \
                | grep -v 'Vulkan\|radv\|/dev/dri' \
                | grep -v "gtk_widget_measure: assertion 'for_size >= -1' failed" || true)
    ui_stop
    [[ -z "$criticals" ]] || {
        printf '%s\n' "$criticals" | head -3 >&2
        fail "NiOn reported a critical that is not the known pre-existing one"
    }
    pass "no new widget criticals (the gtk_widget_measure pair is pre-existing in 2.3.13)"
else
    echo "SKIP: the window test needs build/nion, xdotool and a display"
fi

# ---------------------------------------------------------------- part 4
mutate() {
    local label="$1" expr="$2"
    local dir="$BUILD_DIR/mut-$((++MUT_N))"
    rm -rf "$dir"; mkdir -p "$dir/src"
    cp "$ROOT/src/page-resources.c" "$ROOT/src/page-resources.h" "$dir/src/"
    python3 - "$dir/src/page-resources.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# A navigation that never committed still delivers LOAD_FINISHED, after one
# request has been counted. Reporting a number there is the failure the window
# test caught on 2026-12-09 ("uri= summary=1 request to 1 host.").
mutate "a count without a page host is reported as a measurement" \
    '    if (!resources->page_host)
        return g_strdup("Not measured yet.");

    guint third|||    guint third'

# "Other hosts" without a page is a comparison against nothing.
mutate "hosts are listed without a page host" \
    '    if (!resources || !resources->page_host ||
        g_hash_table_size(resources->hosts) == 0)|||    if (!resources || g_hash_table_size(resources->hosts) == 0)'

# Counting embedded data: URLs as network requests inflates the number.
mutate "embedded data URLs counted as hosts" \
    '    const gchar *host = g_uri_get_host(parsed);
    gchar *result = NULL;|||    const gchar *host = g_uri_get_host(parsed);
    gchar *result = NULL;
    if (!host) { gchar *fallback = g_strdup("embedded"); g_uri_unref(parsed); return fallback; }'

# Comparing hosts case-sensitively turns one server into several.
mutate "host comparison is case-sensitive" \
    'result = g_utf8_strdown(host, -1);|||result = g_strdup(host);'

# A stale report describes the previous page.
mutate "reset keeps the previous counts" \
    'g_hash_table_remove_all(resources->hosts);|||(void)0;'

# "Other host" with no page host is a comparison against nothing.
mutate "every request called third-party without a page host" \
    '    if (!resources || !resources->page_host)
        return 0;

    guint total = nion_page_resources_total(resources);|||    guint total = nion_page_resources_total(resources);'

# A zero would read as "this page asked for nothing".
mutate "nothing measured reported as a count" \
    '    if (total == 0)
        return g_strdup("Not measured yet.");|||    if (total == 0)
        return g_strdup_printf("%u requests.", total);'

# Naming the page at commit must not discard what was already counted.
mutate "naming the page discards earlier counts" \
    '    g_clear_pointer(&resources->page_host, g_free);
    if (page_uri)
        resources->page_host = host_of(page_uri);
}

void
nion_page_resources_note_request|||    g_hash_table_remove_all(resources->hosts);
    g_clear_pointer(&resources->page_host, g_free);
    if (page_uri)
        resources->page_host = host_of(page_uri);
}

void
nion_page_resources_note_request'

echo "NiOn PER-PAGE RESOURCE REPORT (v2.3.14): PASS"
