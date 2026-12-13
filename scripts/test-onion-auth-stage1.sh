#!/usr/bin/env bash
# Onion client authorization (v2.4.0, #8).
#
# Part 1 links the real src/onion-auth.c and src/tor-argv.c: line validation, the
#         private directory (0700), the key file (0600), and the rule that matters
#         most — the Tor option is absent when the feature is off.
# Part 1b repeats it under AddressSanitizer.
# Part 2 asserts the wiring: one call site builds the argv, the option is decided
#         by the usable-key check, the menu reaches the action, a Private Window
#         can read keys but not import one, and the status text says a restart is
#         needed because Tor only reads the directory at start-up.
# Part 3 mutation-tests part 1.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="$ROOT/src"
BUILD_DIR="$(mktemp -d)"
OA_TMP_PATTERN="${TMPDIR:-/tmp}/nion-onionauth-*"
trap 'rm -rf "$BUILD_DIR"; rm -rf $OA_TMP_PATTERN' EXIT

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
       "$ROOT/tests/onion_auth_test.c" \
       "$dir/src/onion-auth.c" \
       "$dir/src/tor-argv.c" \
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
build "$ROOT" "$BUILD_DIR/t" || { cat "$BUILD_DIR/cc.log" >&2; fail "onion auth tests did not compile"; }
run_clean "onion client auth" "$BUILD_DIR/t"
pass "key format, private directory, key file mode and the Tor argv rule"

build "$ROOT" "$BUILD_DIR/t_asan" -fsanitize=address -g || {
    cat "$BUILD_DIR/cc.log" >&2; fail "onion auth tests did not compile with -fsanitize=address"; }
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" run_clean "onion client auth under AddressSanitizer" "$BUILD_DIR/t_asan"
pass "no memory error importing a key (AddressSanitizer)"

# ---------------------------------------------------------------- part 2
python3 - "$SRC" "$ROOT/meson.build" <<'PY' || exit 1
import re
import sys

src, meson_path = sys.argv[1], sys.argv[2]
read = lambda name: open(f"{src}/{name}", encoding="utf-8").read()
onion = read("onion-auth.c")
onion_h = read("onion-auth.h")
argv = read("tor-argv.c")
tor = read("tor-core.c")
ui = read("ui.c")
ui_h = read("ui.h")
main_c = read("main.c")
app = read("app.c")
readme = open(f"{src}/../README.md", encoding="utf-8").read()
meson = open(meson_path, encoding="utf-8").read()

problems = []

for entry in ("'src/onion-auth.c'", "'src/tor-argv.c'"):
    if entry not in meson:
        problems.append(f"meson.build does not build {entry}")

# One builder, and the option is decided by the usable-key check.
if tor.count("nion_tor_argv_build(") != 1:
    problems.append("the Tor argument vector is built in %d places" % tor.count("nion_tor_argv_build("))
if "nion_onion_auth_usable(app->onion_auth_dir)" not in tor:
    problems.append("the option is added without checking that the directory is private and holds a key")
if "g_subprocess_new(" in tor:
    problems.append("a second g_subprocess_new call bypasses the argv builder")

# Private windows: readable, never importable.
if "app->onion_auth_dir = g_strdup(owner->onion_auth_dir)" not in app:
    problems.append("a Private Window cannot read the keys the user already has")
if "app->is_private" not in ui:
    problems.append("the import action does not refuse a Private Window")

# Import is reachable and says the truth about when it takes effect.
if '"import-onion-key"' not in main_c or "win.import-onion-key" not in ui:
    problems.append("the import action is not reachable from the menu")
if "action_import_onion_key" not in ui_h:
    problems.append("action_import_onion_key is not declared in ui.h")
if "takes effect after NiOn restarts" not in ui:
    problems.append("the interface does not say the key needs a restart (Tor reads the directory at start-up)")
if "*.auth_private" not in ui and "NION_ONION_AUTH_SUFFIX" not in ui:
    problems.append("the file dialog does not show auth_private files")

# The private directory is a hard requirement, not a suggestion.
if "S_IRWXG | S_IRWXO" not in onion:
    problems.append("group/other permission bits are not checked")
if "0600" not in onion:
    problems.append("the key file is not created with 0600")
if "nion_onion_auth_validate_line" not in onion_h:
    problems.append("the line validator is not exposed for the tests")

if "onion" not in readme.lower() or "client key" not in readme.lower():
    problems.append("README does not mention onion client keys")

if problems:
    for item in problems:
        print("FAIL: " + item)
    sys.exit(1)
print("PASS: one builder, private dir enforced, restart stated, private windows read-only")
PY

# ---------------------------------------------------------------- part 3
mutate() {
    local label="$1" expr="$2"
    MUT_N=$(( ${MUT_N:-0} + 1 ))
    local dir="$BUILD_DIR/mut-$MUT_N"
    mkdir -p "$dir/src"
    cp "$SRC/onion-auth.c" "$SRC/onion-auth.h" "$SRC/tor-argv.c" "$SRC/tor-argv.h" "$dir/src/"
    python3 - "$dir/src/$3" "$expr" <<'PY' || { fail "mutation '$label' could not be applied"; }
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

# An address of any length is accepted: "example.com.onion:..." gets stored.
mutate "address length not checked" \
    '    if (!host || strlen(host) != NION_ONION_AUTH_ONION_LEN)
        return FALSE;|||    if (!host)
        return FALSE;' onion-auth.c

# Base32 charset not checked: a typed address with "1" or "0" is stored and Tor
# then refuses to start with it.
mutate "address charset not checked" \
    '        if (!((c >= '"'"'a'"'"' && c <= '"'"'z'"'"') || (c >= '"'"'2'"'"' && c <= '"'"'7'"'"')))
            return FALSE;|||' onion-auth.c

# A short key accepted: Tor reports a start-up failure instead of the dialog.
mutate "secret length not checked" \
    '            valid = decoded != NULL && decoded_len == NION_ONION_AUTH_SECRET_BYTES;|||            valid = decoded != NULL;' onion-auth.c

# Multi-key files silently truncated to the first key.
mutate "multi-key file truncated silently" \
    '        if (found > 1) {
            g_set_error_literal(error, G_FILE_ERROR, G_FILE_ERROR_INVAL,
                                "The file holds more than one key. Import one key at a time.");
            g_strfreev(lines);
            g_free(only);
            return NULL;
        }|||' onion-auth.c

# A directory other users can read is passed to Tor anyway.
mutate "world-readable directory accepted" \
    '    if ((st.st_mode & (S_IRWXG | S_IRWXO)) != 0) {|||    if (FALSE) {' onion-auth.c

# The file mode is not re-applied to a file that already exists. The creation mode
# alone is NOT listed as a mutation: changing 0600 to 0644 there is unobservable
# from outside, because the chmod below it sets the final mode either way. What is
# observable — and what this targets — is that chmod.
mutate "mode not re-applied to an existing file" \
    '    g_chmod(path, 0600);|||' onion-auth.c

# The option added even when the feature is off.
mutate "option added unconditionally" \
    '    if (onion_auth_dir && *onion_auth_dir) {|||    if (TRUE) {' tor-argv.c

echo "NiOn ONION CLIENT AUTHORIZATION (v2.4.0 #8): PASS"
