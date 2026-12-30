#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

fail=0
pass() { printf 'PASS  %s\n' "$*"; }
failmsg() { printf 'FAIL  %s\n' "$*" >&2; fail=1; }

printf 'NiOn compatibility: HTTPS-First static checks\n\n'

grep -Fq "version: files('release/manifest/NION_VERSION')" meson.build && pass 'Meson uses canonical release version' || failmsg 'Meson canonical version source missing'
grep -rq 'onion_host ? "http://" : "https://"' src && pass 'schemeless clearnet prefers HTTPS; onion prefers HTTP' || failmsg 'address resolution invariant missing'
grep -rq 'nion_uri_is_http_clearnet' src && pass 'plain HTTP clearnet detector present' || failmsg 'HTTP detector missing'
grep -rq 'Unencrypted clearnet connection' src && pass 'warning UI present' || failmsg 'warning UI missing'
grep -rq 'tab->http_warning_decision = g_object_ref(decision)' src && pass 'policy decision retained for async confirmation' || failmsg 'async policy retention missing'
grep -rEq 'webkit_policy_decision_use\(tab->http_warning_decision\)|nion_policy_decision_use_for_uri\(tab, tab->http_warning_decision, tab->http_warning_uri\)' src && pass 'Continue resumes original navigation decision' || failmsg 'Continue policy use missing'
grep -rq 'webkit_policy_decision_ignore(tab->http_warning_decision)' src && pass 'Cancel blocks pending HTTP navigation' || failmsg 'Cancel policy ignore missing'
grep -rq 'if (!uri || !\*uri || nion_uri_is_onion(uri))' src && pass '.onion excluded from clearnet HTTP warning' || failmsg '.onion exclusion missing'
grep -rq 'http_allowed_origin' src && pass 'per-tab temporary HTTP-origin allowance present' || failmsg 'temporary HTTP-origin allowance missing'
grep -rq 'nion_https_only_blocks_http' src && pass 'HTTPS-only refusal predicate present' || failmsg 'HTTPS-only refusal predicate missing'
grep -rq 'Plain HTTP was refused' src && pass 'HTTPS-only refusal page present' || failmsg 'HTTPS-only refusal page missing'
grep -rq 'https-only' src && pass 'HTTPS-only preference key present' || failmsg 'HTTPS-only preference missing'

if (( fail )); then
  printf '\nSTAGE 1 STATIC CHECK: FAIL\n'
  exit 1
fi
printf '\nSTAGE 1 STATIC CHECK: PASS\n'
printf 'Run ./scripts/run-dev.sh and complete the runtime cases at the top of TESTING.md.\n'
