#!/usr/bin/env bash
# The AppStream <release> date (v2.3.16).
#
# Why this exists: data/io.github.jeannesbryan.Nion.metainfo.xml.in carried the
# literal date="2026-11-01". It was not the date of 2.3.14 (released 2026-12-01)
# nor of 2.3.15 (released 2026-12-08); it was simply never updated, so two
# releases shipped a wrong release date to GNOME Software and every other
# AppStream consumer. appstreamcli validate accepted it, because any well-formed
# date is valid: the validator never claimed the date was true.
#
# The date is now a manifest fact (release/manifest/RELEASE_DATE), substituted by
# meson like @NION_VERSION@. This test proves the guard fails closed, which is
# the part that cannot be shown by grepping for a placeholder:
#
#   part 1 - the real tree loads a plausible date
#   part 2 - the loader rejects malformed, impossible, future, empty, duplicated
#            and missing values (each of these MUST fail; a guard that accepts
#            them is decorative)
#   part 3 - the template, meson wiring and build-time assertion exist, so a
#            substituted artifact cannot silently keep a stale date
#
# Part 2 runs against a throwaway NION_ROOT, so the real manifest is never
# touched: one positive case per unchanged file would otherwise make the whole
# harness untrustworthy (it would "pass" by never reading anything).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
source "$ROOT/scripts/manifest.sh"

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }
skip() { echo "SKIP: $*"; }

assertions=0
check() { assertions=$((assertions + 1)); pass "$*"; }

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# ---------------------------------------------------------------------------
# Part 1 - the real tree
# ---------------------------------------------------------------------------
[[ -s release/manifest/RELEASE_DATE ]] || fail "release/manifest/RELEASE_DATE is missing or empty"
[[ "$(wc -l < release/manifest/RELEASE_DATE)" -eq 1 ]] || fail "RELEASE_DATE must be exactly one line"
[[ "$NION_RELEASE_DATE" =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]] || fail "RELEASE_DATE is not YYYY-MM-DD: $NION_RELEASE_DATE"
[[ "$NION_RELEASE_DATE" == "$(tr -d '\r\n' < release/manifest/RELEASE_DATE)" ]] || fail "NION_RELEASE_DATE does not match the manifest file"
check "release date loaded from manifest ($NION_RELEASE_DATE)"

# The harness itself: a copy of the manifest tree with a good date must pass.
# Without this, part 2 could be green simply because every invocation fails.
prepare_root() { # $1 = temp root, $2 = value to write (or '' to delete the file)
    local root="$1" value="$2"
    rm -rf "$root"
    mkdir -p "$root/release/manifest"
    cp release/manifest/* "$root/release/manifest/"
    if [[ -z "$value" ]]; then
        rm -f "$root/release/manifest/RELEASE_DATE"
    else
        printf '%s\n' "$value" > "$root/release/manifest/RELEASE_DATE"
    fi
}

loads_ok() { # $1 = temp root
    ( NION_ROOT="$1" ; source "$ROOT/scripts/manifest.sh" ) >/dev/null 2>&1
}

prepare_root "$TMP/good" "$NION_RELEASE_DATE"
loads_ok "$TMP/good" || fail "a valid RELEASE_DATE did not load (the negative controls below would prove nothing)"
check "harness positive control: a valid date loads"

# ---------------------------------------------------------------------------
# Part 2 - values that must be refused
# ---------------------------------------------------------------------------
reject() { # $1 = label, $2 = value to write ('' = remove the file)
    prepare_root "$TMP/bad" "$2"
    if loads_ok "$TMP/bad"; then
        fail "RELEASE_DATE was accepted but must be refused: $1"
    fi
    check "refused: $1"
}

reject "unpadded 2026-2-8"            '2026-2-8'
reject "month 13 (2026-13-01)"        '2026-13-01'
reject "day 00 (2026-12-00)"          '2026-12-00'
reject "non-existent day (2026-02-30)" '2026-02-30'
reject "day-month-year order"         '08-12-2026'
reject "a word (tomorrow)"            'tomorrow'
reject "trailing text (2026-12-08x)"  '2026-12-08x'
reject "empty file"                   ''
reject "two lines"                    "$(printf '2026-12-08\n2026-12-09')"
reject "far future (next year+)"      "$(date -d '+400 days' +%F)"

# One day ahead is deliberately allowed: the author's timezone can be a day
# ahead of a UTC builder (UTC+13 vs UTC-11), and refusing that would block a
# release for a reason that is not a mistake.
prepare_root "$TMP/ahead" "$(date -d '+1 day' +%F)"
loads_ok "$TMP/ahead" || fail "a date one day ahead (timezone tolerance) was refused"
check "allowed: one day ahead (timezone tolerance)"

# ---------------------------------------------------------------------------
# Part 3 - the template, the meson wiring and the build-time assertion
# ---------------------------------------------------------------------------
grep -Fq '@RELEASE_DATE@' data/io.github.jeannesbryan.Nion.metainfo.xml.in \
    || fail "the AppStream template does not use the @RELEASE_DATE@ placeholder"
check "template uses the release date placeholder"

# The specific bug: a literal date in the release entry of the template.
if grep -Eq '<release version="@NION_VERSION@" date="[0-9]{4}-[0-9]{2}-[0-9]{2}"' \
        data/io.github.jeannesbryan.Nion.metainfo.xml.in; then
    fail "the AppStream template still carries a literal date for the current release"
fi
check "template carries no literal date for the current release"

grep -Fq "fs.read('release/manifest/RELEASE_DATE')" meson.build \
    || fail "meson does not read release/manifest/RELEASE_DATE"
grep -Fq "metainfo_conf.set('RELEASE_DATE'" meson.build \
    || fail "meson does not substitute RELEASE_DATE into the metainfo"
check "meson substitutes the manifest date into the metainfo"

grep -Fq 'AppStream release date is not the manifest date' scripts/build-appimage.sh \
    || fail "build-appimage.sh does not verify the substituted date in the AppImage"
check "build-appimage.sh verifies the date in the built artifact"

if grep -Eq 'date="[0-9]{4}-[0-9]{2}-[0-9]{2}"' scripts/build-appimage.sh; then
    fail "build-appimage.sh pins a literal AppStream date"
fi
check "build-appimage.sh pins no literal AppStream date"

# A configured build directory must agree with the manifest. This runs after
# `meson setup --reconfigure`; a stale directory configured before RELEASE_DATE
# existed would otherwise keep installing the old date.
if [[ -f build/io.github.jeannesbryan.Nion.metainfo.xml ]]; then
    if grep -Fq "version=\"$NION_VERSION\" date=\"$NION_RELEASE_DATE\"" \
            build/io.github.jeannesbryan.Nion.metainfo.xml; then
        check "configured build directory carries the manifest date"
    else
        echo "  configured release entry:" >&2
        grep -F "<release version=\"$NION_VERSION\"" build/io.github.jeannesbryan.Nion.metainfo.xml >&2 || true
        fail "build/ was configured before the manifest date existed; run: meson setup build --reconfigure"
    fi
else
    skip "build/ is not configured, so the generated metainfo is not checked here"
fi

echo
echo "ALL CHECKS PASSED ($assertions assertions)"
