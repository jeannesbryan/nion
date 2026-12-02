#!/usr/bin/env bash
# NION_TOR_BINARY override in the AppImage wrapper (v2.3.15).
#
# Why this exists: until 2.3.14 packaging/AppRun did
#
#     export NION_TOR_BINARY="$HERE/usr/lib/nion/tor/tor"
#
# unconditionally. Anything a caller put in NION_TOR_BINARY was thrown away, so
# `NION_TOR_BINARY=/bin/false NiOn.AppImage` still started the bundled Tor and
# bootstrapped to 100%. That is not cosmetic: a run that believes it disabled
# Tor is measuring something else, and that belief already produced a wrong
# conclusion once (docs/spike-v2.3.14-resource-report.md, section 5).
#
# The fix honours a preset value, announces it on stderr, and refuses to fall
# back to the bundled Tor when the preset value is not executable.
#
# The test builds a throwaway APPDIR whose "nion" binary is a stub that records
# the environment AppRun hands it. Nothing GTK, no network, no Tor.
#
# Part 3 is mutation testing: each mutation puts one old behaviour back and the
# assertions of part 2 must notice. Without it this script would only prove
# that bash works.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
APPRUN_SRC="$ROOT/packaging/AppRun"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

assertions=0
check() { assertions=$((assertions + 1)); pass "$*"; }

make_appdir() { # $1 = destination, $2 = optional AppRun to install instead
    local d="$1" src="${2:-$APPRUN_SRC}"
    mkdir -p "$d/usr/bin" "$d/usr/lib/nion/tor" "$d/usr/lib/nion/webkit-exec"
    cp "$src" "$d/AppRun"
    chmod +x "$d/AppRun"

    cat > "$d/usr/bin/nion" <<'STUB'
#!/bin/sh
{
    echo "NION_TOR_BINARY=${NION_TOR_BINARY-<unset>}"
    echo "APPDIR=${APPDIR-<unset>}"
    echo "WEBKIT_EXEC_PATH=${WEBKIT_EXEC_PATH-<unset>}"
    echo "NION_ALLOW_SYSTEM_TOR=${NION_ALLOW_SYSTEM_TOR-<unset>}"
    echo "argv=$*"
} > "$NION_TEST_OUT"
STUB
    chmod +x "$d/usr/bin/nion"

    cat > "$d/usr/lib/nion/tor/tor" <<'STUB'
#!/bin/sh
echo "tor 0.9.9-stub"
STUB
    chmod +x "$d/usr/lib/nion/tor/tor"
}

# $1 = appdir, $2 = extra env assignments (may be empty), rest = argv
run_apprun() {
    local d="$1" extra="$2"
    shift 2
    rm -f "$TMP/out" "$TMP/err"
    # shellcheck disable=SC2086
    env -u NION_TOR_BINARY -u NION_ALLOW_SYSTEM_TOR $extra NION_TEST_OUT="$TMP/out" \
        "$d/AppRun" "$@" >"$TMP/err" 2>&1
}

env_value() { # $1 = key
    [ -f "$TMP/out" ] || return 1
    sed -n "s/^$1=//p" "$TMP/out" | head -n1
}

# ---- the three behaviours, as reusable predicates (part 3 reuses them) ------
assert_default_is_bundled() { # $1 = appdir
    run_apprun "$1" ""
    [ "$(env_value NION_TOR_BINARY)" = "$1/usr/lib/nion/tor/tor" ]
}

assert_override_reaches_app() { # $1 = appdir, $2 = value
    run_apprun "$1" "NION_TOR_BINARY=$2"
    [ "$(env_value NION_TOR_BINARY)" = "$2" ]
}

assert_override_is_announced() { # $1 = appdir, $2 = value
    run_apprun "$1" "NION_TOR_BINARY=$2"
    grep -q "using NION_TOR_BINARY=$2" "$TMP/err"
}

assert_broken_override_stops() { # $1 = appdir
    run_apprun "$1" "NION_TOR_BINARY=/nonexistent/nope"
    [ $? -eq 2 ] || return 1
    grep -q "is not executable" "$TMP/err" || return 1
    [ ! -f "$TMP/out" ]
}

# ---------------------------------------------------------------- part 1
BASE="$TMP/appdir"
make_appdir "$BASE"
BUNDLED="$BASE/usr/lib/nion/tor/tor"

assert_default_is_bundled "$BASE" \
    || fail "with no override the bundled Tor should be used (nion saw '$(env_value NION_TOR_BINARY)')"
check "no override: the bundled Tor is used"

run_apprun "$BASE" ""
grep -q "using NION_TOR_BINARY" "$TMP/err" && fail "no override should not print an override notice"
check "no override: no override notice on stderr"

run_apprun "$BASE" ""
[ "$(env_value APPDIR)" = "$BASE" ] || fail "APPDIR was not exported"
[ "$(env_value WEBKIT_EXEC_PATH)" = "$BASE/usr/lib/nion/webkit-exec" ] \
    || fail "WEBKIT_EXEC_PATH was not exported"
check "the rest of the AppRun environment is still exported"

# ---------------------------------------------------------------- part 2
assert_override_reaches_app "$BASE" /bin/false \
    || fail "NION_TOR_BINARY=/bin/false was ignored; nion saw '$(env_value NION_TOR_BINARY)'"
check "a preset NION_TOR_BINARY reaches the application"

assert_override_is_announced "$BASE" /bin/false \
    || { cat "$TMP/err" >&2; fail "the override was applied silently"; }
check "the override is announced on stderr (not silent)"

run_apprun "$BASE" "NION_TOR_BINARY=/bin/false NION_ALLOW_SYSTEM_TOR=1"
[ "$(env_value NION_ALLOW_SYSTEM_TOR)" = "<unset>" ] \
    || fail "NION_ALLOW_SYSTEM_TOR leaked into the application"
check "NION_ALLOW_SYSTEM_TOR is still unset when an override is used"

assert_broken_override_stops "$BASE" \
    || { cat "$TMP/err" >&2; fail "a non-executable override must stop the start with rc=2 and an explanation"; }
check "a non-executable override stops the start instead of silently using the bundled Tor"

run_apprun "$BASE" "NION_TOR_BINARY=$BUNDLED" --appimage-diagnose
grep -q "Tor=$BUNDLED" "$TMP/err" \
    || { cat "$TMP/err" >&2; fail "--appimage-diagnose does not report the effective Tor binary"; }
grep -q "PASS executable: $BUNDLED" "$TMP/err" \
    || { cat "$TMP/err" >&2; fail "--appimage-diagnose does not check the effective Tor binary"; }
check "--appimage-diagnose reports and checks the effective Tor binary"

# ---------------------------------------------------------------- part 3
mutate() { # $1 = label, $2 = sed expression, $3 = predicate, rest = predicate args
    local label="$1" expr="$2" pred="$3" dir="$TMP/mut"
    shift 3
    rm -rf "$dir"
    make_appdir "$dir"
    sed -i "$expr" "$dir/AppRun"
    cmp -s "$dir/AppRun" "$APPRUN_SRC" && fail "mutation '$label' changed nothing"
    if "$pred" "$dir" "$@"; then
        fail "mutation '$label' survived: the assertions still pass with the old behaviour back"
    fi
    pass "mutation caught: $label"
}

# M1 - the 2.3.14 behaviour: overwrite whatever the caller set.
sed_unconditional='s|^export NION_TOR_BINARY="\${NION_TOR_BINARY:-\$nion_bundled_tor}"$|export NION_TOR_BINARY="$nion_bundled_tor"|'
mutate "the override is overwritten again (2.3.14 behaviour)" "$sed_unconditional" \
    assert_override_reaches_app /bin/false

# M2 - honour the override but stop refusing a broken one.
mutate "the executability check is gone" 's|^    exit 2$|    :|' assert_broken_override_stops

# M3 - honour the override silently.
mutate "the override is applied without a word" \
    's|^  echo "NiOn: using NION_TOR_BINARY|  : "NiOn: using NION_TOR_BINARY|' \
    assert_override_is_announced /bin/false

# M4 - drop the override entirely and always ship the bundled path as default
# (this is not a regression of the fix, it is the negative control for part 1:
# if the default assertion could never fail, part 1 proves nothing).
mutate "the bundled default is dropped" \
    's|^export NION_TOR_BINARY="${NION_TOR_BINARY:-$nion_bundled_tor}"$|export NION_TOR_BINARY="/nonexistent/default"|' \
    assert_default_is_bundled

echo
echo "ALL CHECKS PASSED ($assertions assertions plus 4 mutations)"
