#!/usr/bin/env bash
# Safer must not run JavaScript on unencrypted origins (v2.4.0, #3).
#
# Part 1 links the real src/per-site.c and runs the policy over
# {Standard, Safer, Safest} x {https, http, HTTP, http .onion, https .onion,
# about:, data:, file:, nion:, unparsable} x {no rule, allow, deny}.
# Part 1b repeats it under AddressSanitizer.
# Part 2 asserts the wiring a unit test cannot see: the policy has exactly one
#         decision point, the UI reports the override instead of lying, and the
#         documents say what the code does.
# Part 3 mutation-tests part 1, so a detector that stopped detecting fails loud.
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
       "$ROOT/tests/per_site_js_test.c" \
       "$dir/src/per-site.c" \
       "$dir/src/util.c" \
       "$dir/src/navigation.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "policy tests did not compile"; }
run_clean "Safer policy" "$BUILD_DIR/t"
pass "truth table over three levels, nine URI shapes and three rule states, compiled from src/per-site.c"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "policy tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "Safer policy under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error evaluating the policy (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" <<'PY' || exit 1
import re
import sys

src = sys.argv[1]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
per_site = read("per-site.c")
per_site_h = read("per-site.h")
site_data = read("site-data.c")
webview = read("webview.c")
ui = read("ui.c")
readme = open(f"{src}/../README.md", encoding="utf-8").read()
testing = open(f"{src}/../TESTING.md", encoding="utf-8").read()

problems = []

# One decision point. If a second copy of "which scheme is unsafe" appears in the
# view layer, the two copies will drift and the audit panel will describe a
# policy the engine is not applying.
if "set_enable_javascript" in webview:
    problems.append("webview.c sets JavaScript itself, so the decision has a second home")

apply_fn = re.search(r"void nion_apply_site_javascript\(.*?\n\}", per_site, re.S)
if not apply_fn:
    problems.append("src/per-site.c has no nion_apply_site_javascript")
elif "nion_site_javascript_enabled_for_uri" not in apply_fn.group(0):
    problems.append("nion_apply_site_javascript does not read the shared policy function")

gate_calls = per_site.count("nion_safer_blocks_javascript_for_uri(")
if gate_calls != 2:  # one definition, one call from the policy function
    problems.append(f"the Safer gate is referenced {gate_calls} times in per-site.c, expected 2")

policy = re.search(r"gboolean nion_site_javascript_enabled_for_uri\(.*?\n\}", per_site, re.S)
if not policy:
    problems.append("src/per-site.c has no nion_site_javascript_enabled_for_uri")
elif "nion_safer_blocks_javascript_for_uri" not in policy.group(0):
    problems.append("the policy function ignores the Safer gate")

if "nion_safer_blocks_javascript_for_uri" not in per_site_h:
    problems.append("the gate is not declared in per-site.h, so the UI cannot report it")

# The UI must not pretend the switch worked. Both places matter: the switch
# handler and the status label that describes the effective state.
if "nion_safer_blocks_javascript_for_uri" not in site_data:
    problems.append("the site panel never asks whether Safer is overriding the rule")
if "SAFER LEVEL BLOCKS JAVASCRIPT ON PLAIN HTTP" not in site_data:
    problems.append("turning the switch on gives no visible reason for it springing back")
if "Disabled by Safer level" not in site_data:
    problems.append("the JavaScript status label does not name the Safer level")

# Documents are part of the behaviour: the README described Safer as keeping
# JavaScript available everywhere, which is what this change ends.
if "keeps JavaScript and permission-gated MediaStream available" in readme:
    problems.append("README still says Safer keeps JavaScript available everywhere")
if ".onion" not in readme.split("**Safer**")[1].split("\n-")[0]:
    problems.append("README does not say the Safer rule includes .onion over http")
if "SAFER" not in ui or "plain http://" not in ui:
    problems.append("the in-app security-level description still describes the old Safer")
if "Safer" not in testing or "neverssl" not in testing:
    problems.append("TESTING.md has no manual step for the new Safer behaviour")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: one decision point, an honest site panel, and documents that match")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/per-site.c" "$SRC/per-site.h" "$SRC/util.c" "$SRC/util.h" \
       "$SRC/navigation.c" "$SRC/navigation.h" "$SRC/types.h" "$dir/src/"
    python3 - "$dir/src/per-site.c" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# The feature itself, removed.
mutate "Safer gate not applied to the policy" \
    '    if (nion_safer_blocks_javascript_for_uri(app, uri))
        return FALSE;
|||'

# The level is what makes the rule conditional; without it Standard loses
# JavaScript on every plain http page.
mutate "gate fires at every level" \
    'app->security_level != NION_SECURITY_SAFER || !uri|||FALSE || !uri'

# Failing open on an address that cannot be parsed.
mutate "unparsable address counts as encrypted" \
    '        g_clear_error(&error);
        return TRUE;|||        g_clear_error(&error);
        return FALSE;'

# An exception for onion services, which is exactly the silent special case the
# roadmap refused.
mutate "onion over http exempted" \
    '    gboolean plain_http = scheme && g_ascii_strcasecmp(scheme, "http") == 0;
    g_uri_unref(parsed);
    return plain_http;|||    const gchar *host = g_uri_get_host(parsed);
    gboolean onion = host && g_str_has_suffix(host, ".onion");
    gboolean plain_http = scheme && g_ascii_strcasecmp(scheme, "http") == 0;
    g_uri_unref(parsed);
    return plain_http && !onion;'

# Blocking https too would make the level unusable, and the table catches it.
mutate "every scheme blocked at Safer" \
    '    gboolean plain_http = scheme && g_ascii_strcasecmp(scheme, "http") == 0;|||    gboolean plain_http = TRUE; (void)scheme;'

# Applying the gate at Safest instead of Safer: plausible-looking, wrong level.
mutate "gate attached to the wrong level" \
    'app->security_level != NION_SECURITY_SAFER|||app->security_level != NION_SECURITY_SAFEST'

echo "NiOn SAFER PLAIN HTTP JAVASCRIPT (v2.4.0 #3): PASS"
