#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

expected=(
  AGENTS.md
  BUILDING.md
  CHANGELOG.md
  PRIVACY.md
  README.md
  SECURITY.md
  TESTING.md
  THIRD_PARTY_NOTICES.md
)

mapfile -t actual < <(find . -maxdepth 1 -type f -name '*.md' -printf '%f\n' | sort)
mapfile -t wanted < <(printf '%s\n' "${expected[@]}" | sort)
[[ "${actual[*]}" == "${wanted[*]}" ]] || {
  printf 'Expected root Markdown:\n%s\n' "${wanted[*]}" >&2
  printf 'Actual root Markdown:\n%s\n' "${actual[*]}" >&2
  fail "root Markdown set is not consolidated"
}
pass "root Markdown consolidated"

for removed in APPIMAGE.md GITHUB_RELEASE.md REPOSITORY.md ROADMAP.md TOR_RUNTIME.md UPGRADING.md; do
  [[ ! -e "$removed" ]] || fail "obsolete/duplicate document remains: $removed"
done
pass "obsolete/duplicate root documentation removed"

grep -Fq '## Main features' README.md || fail "README feature section missing"
grep -Fq '## Strengths' README.md || fail "README strengths section missing"
grep -Fq '## Limitations' README.md || fail "README limitations section missing"
grep -Fq '## Keyboard shortcuts' README.md || fail "README shortcuts section missing"
grep -Fq '## Build from source' README.md || fail "README concise build section missing"
pass "README is product-focused"

grep -Fq '## Build the AppImage' BUILDING.md || fail "BUILDING AppImage procedure missing"
grep -Fq '## GitHub release' BUILDING.md || fail "BUILDING GitHub release procedure missing"
grep -Fq 'A manual release after local validation' BUILDING.md || fail "BUILDING manual release procedure missing"
grep -Fq '## Bundled Tor' BUILDING.md || fail "BUILDING Tor packaging notes missing"
pass "technical build/release guidance consolidated"

grep -Fq '## Private Window' PRIVACY.md || fail "PRIVACY Private Window boundary missing"
grep -Fq '## Release gate' TESTING.md || fail "TESTING release gate missing"
pass "privacy/testing documentation retained"

# --- Bridge transport documentation must match src/bridge.c (2.4.0, #9) ---
# The array in src/bridge.c is the only truth about which transports NiOn enables.
# README.md used to say it supported "every transport its verified Tor Expert
# Bundle ships", which is false: the bundled lyrebird 0.10.0 also answers
# `CMETHOD snowflake` (measured 2026-12-13). This check locks the document to the
# code in both directions, so neither side can drift without someone noticing.
bridge_src="src/bridge.c"
[[ -r "$bridge_src" ]] || fail "$bridge_src is missing"

# "    { \"obfs4\",     \"lyrebird\" },"  ->  obfs4:lyrebird
mapfile -t transports < <(sed -n '/nion_bridge_transports\[\] *=/,/^};/p' "$bridge_src" \
  | sed -n 's/^[[:space:]]*{[[:space:]]*"\([^"]*\)"[[:space:]]*,[[:space:]]*"\([^"]*\)"[[:space:]]*}.*/\1:\2/p')

# Fail closed. An empty or implausibly short parse means the pattern went stale --
# that is a broken check, not "NiOn enables nothing".
(( ${#transports[@]} >= 4 )) || fail "parsed ${#transports[@]} transport(s) out of $bridge_src, expected at least 4 (stale pattern?)"

bridge_doc="$(sed -n '/^### Bridges (censorship circumvention)/,/^### /p' README.md)"
[[ -n "$bridge_doc" ]] || fail "README Bridges section not found"

for pair in "${transports[@]}"; do
  method="${pair%%:*}"
  binary="${pair##*:}"
  grep -Fq -- "\`$method\`" <<<"$bridge_doc" \
    || fail "README Bridges section never names enabled transport '$method'"
  grep -Fq -- "\`$binary\`" <<<"$bridge_doc" \
    || fail "README Bridges section never names binary '$binary' (needed by '$method')"
done
pass "README names all ${#transports[@]} transports and their binaries from $bridge_src"

if grep -Fq 'every transport its verified Tor Expert Bundle ships' README.md; then
  fail "README still claims it supports every bundled transport; the bundle's lyrebird also answers CMETHOD snowflake"
fi
grep -Fq 'snowflake' <<<"$bridge_doc" \
  || fail "README Bridges section no longer explains why snowflake is deliberately not exposed"

# Two-way lock: if the code ever enables snowflake, the document above becomes a
# lie, so this fails and names both files that must change together.
for pair in "${transports[@]}"; do
  [[ "${pair%%:*}" != "snowflake" ]] \
    || fail "src/bridge.c now enables snowflake: update README.md and TESTING.md step 4 in the same commit"
done
pass "README transport claims match the code, including the deliberate snowflake exclusion"

if [[ -e release/manifest/README.md ]]; then
  fail "release/manifest/README.md should be consolidated into BUILDING.md"
fi
pass "manifest documentation consolidated"

echo "NION DOCUMENTATION CONSOLIDATION CHECK: PASS"
