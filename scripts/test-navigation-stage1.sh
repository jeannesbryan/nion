#!/usr/bin/env bash
# Local-network URI gate and HTTPS upgrade (NiOn 2.4.2).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$(mktemp -d)"
trap 'rm -rf "$BUILD_DIR"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

command -v cc >/dev/null 2>&1 || fail "no C compiler"
pkg-config --exists gtk4 || fail "gtk4 dev files missing"
pkg-config --exists webkitgtk-6.0 || fail "webkitgtk-6.0 dev files missing"

CFLAGS="$(pkg-config --cflags gtk4 webkitgtk-6.0)"
LIBS="$(pkg-config --libs gtk4 webkitgtk-6.0)"

cc -std=c11 -O1 -Wall -Wextra -Wno-unused-parameter -I"$ROOT/src" $CFLAGS \
   -o "$BUILD_DIR/navigation_test" \
   "$ROOT/tests/navigation_test.c" \
   "$ROOT/src/navigation.c" \
   $LIBS 2>"$BUILD_DIR/cc.log" || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "navigation tests did not compile"
}

"$BUILD_DIR/navigation_test" >"$BUILD_DIR/run.log" 2>&1
rc=$?
cat "$BUILD_DIR/run.log"
[[ $rc -eq 0 ]] || fail "navigation tests failed (exit $rc)"
grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || fail "navigation tests did not report a clean run"
pass "local-network table and HTTPS upgrade, compiled from src/navigation.c"

cc -std=c11 -O1 -Wall -Wextra -Wno-unused-parameter -fsanitize=address -g \
   -I"$ROOT/src" $CFLAGS \
   -o "$BUILD_DIR/navigation_test_asan" \
   "$ROOT/tests/navigation_test.c" \
   "$ROOT/src/navigation.c" \
   $LIBS 2>"$BUILD_DIR/cc.log" || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "navigation tests did not compile with AddressSanitizer"
}
ASAN_OPTIONS="detect_leaks=1:abort_on_error=0" "$BUILD_DIR/navigation_test_asan" \
    >"$BUILD_DIR/run.log" 2>&1 || {
    cat "$BUILD_DIR/run.log" >&2
    fail "navigation tests failed under AddressSanitizer"
}
grep -q "AddressSanitizer" "$BUILD_DIR/run.log" && fail "AddressSanitizer finding in navigation tests"
pass "navigation tests clean under AddressSanitizer"

cc -std=c11 -O1 -Wall -Wextra -Wno-unused-parameter -fsanitize=address -g \
   -I"$ROOT/src" -I"$ROOT/build" $CFLAGS \
   -o "$BUILD_DIR/preferences_load_test" \
   "$ROOT/tests/preferences_load_test.c" \
   "$ROOT/src/settings.c" \
   "$ROOT/src/reader.c" \
   "$ROOT/src/util.c" \
   $LIBS 2>"$BUILD_DIR/cc.log" || {
    cat "$BUILD_DIR/cc.log" >&2
    fail "preferences load test did not compile"
}
ASAN_OPTIONS="detect_leaks=0:abort_on_error=0" "$BUILD_DIR/preferences_load_test" \
    >"$BUILD_DIR/run.log" 2>&1 || {
    cat "$BUILD_DIR/run.log" >&2
    fail "preferences load test failed"
}
cat "$BUILD_DIR/run.log"
grep -qE '[0-9]+ checks, 0 failed' "$BUILD_DIR/run.log" || fail "preferences load test did not report a clean run"
grep -q "AddressSanitizer" "$BUILD_DIR/run.log" && fail "AddressSanitizer finding while loading preferences"
pass "Reader preferences survive a reload, including under AddressSanitizer"

python3 - "$ROOT/src/settings.c" <<'PY' || exit 1
import re, sys
text = open(sys.argv[1], encoding="utf-8").read()
load = re.search(r"void nion_load_preferences\(.*?\n\}", text, re.S)
if not load:
    print("FAIL: nion_load_preferences missing")
    sys.exit(1)
body = load.group(0)
free_at = body.rfind("g_key_file_free(key_file)")
reader_at = body.find('g_key_file_has_key(key_file, "Reader"')
if free_at < 0 or reader_at < 0 or free_at < reader_at:
    print("FAIL: Reader preferences are read after the key file is freed")
    sys.exit(1)
print("PASS: Reader preferences are read before the key file is freed")
PY

echo "NiOn NAVIGATION GATE (v2.4.2): PASS"
