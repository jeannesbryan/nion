#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
source "$ROOT/scripts/manifest.sh"
VERSION="$NION_VERSION"
fail=0

pass() { printf 'PASS  %s\n' "$*"; }
warn() { printf 'WARN  %s\n' "$*"; }
failmsg() { printf 'FAIL  %s\n' "$*" >&2; fail=1; }

printf 'NiOn %s release preflight\n\n' "$VERSION"

for tool in bash grep awk sed find stat sha256sum python3; do
  command -v "$tool" >/dev/null 2>&1 && pass "tool: $tool" || failmsg "missing tool: $tool"
done

printf '\n== Canonical release manifest ==\n'
if ./scripts/test-manifest-1.2.1.sh >/dev/null; then
  pass '1.2.1 version/dependency manifest static check'
else
  failmsg '1.2.1 version/dependency manifest static check failed'
fi
[[ "$VERSION" == "$(tr -d '\r\n' < release/manifest/NION_VERSION)" ]] && pass 'NiOn version loaded from manifest' || failmsg 'NiOn manifest version mismatch'
[[ "$NION_APPIMAGE_BASENAME" == "NiOn-${VERSION}-${NION_APPIMAGE_ARCH}.AppImage" ]] && pass 'AppImage name derived from manifest' || failmsg 'AppImage name derivation mismatch'
[[ -n "$NION_GTK_TESTED_VERSION" && -n "$NION_WEBKITGTK_TESTED_VERSION" && -n "$NION_GLIB_TESTED_VERSION" ]] && \
  pass 'stable dependency baseline loaded from manifest' || failmsg 'stable dependency baseline missing'

printf '\n== Release metadata ==\n'
grep -Fq "version: files('release/manifest/NION_VERSION')" meson.build && pass 'Meson reads canonical version file' || failmsg 'Meson version source mismatch'
grep -Fq '@NION_VERSION@' data/io.github.jeannesbryan.Nion.metainfo.xml.in && pass 'AppStream version is generated' || failmsg 'AppStream version placeholder missing'
grep -Fq '@RELEASE_DATE@' data/io.github.jeannesbryan.Nion.metainfo.xml.in && pass 'AppStream release date is generated' || failmsg 'AppStream release date placeholder missing'
[[ "$NION_RELEASE_DATE" =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]] && pass "release date loaded from manifest ($NION_RELEASE_DATE)" || failmsg 'release date missing from manifest'
# When this tree is the tagged release, the shipped date must be the date of the
# commit the tag points at. Otherwise a release built from older commits would
# advertise a date that no artifact can back up. Untagged trees (a development
# build) cannot be checked this way, so they say so instead of passing silently.
if command -v git >/dev/null 2>&1 && git rev-parse --git-dir >/dev/null 2>&1; then
  # In CI the tag ref is not always fetched (checkout is shallow), so prefer the
  # commit the workflow says it is building. Without this the guard would fall
  # through to the WARN branch precisely on the runs that produce artifacts.
  release_commit=''
  if [[ "${GITHUB_REF_TYPE:-}" == 'tag' && -n "${GITHUB_SHA:-}" ]]; then
    release_commit="$GITHUB_SHA"
  elif git rev-parse -q --verify "refs/tags/v$VERSION" >/dev/null 2>&1; then
    release_commit="v$VERSION"
  fi
  if [[ -n "$release_commit" ]]; then
    release_commit_date="$(git log -1 --format=%cs "$release_commit")"
    if [[ "$release_commit_date" == "$NION_RELEASE_DATE" ]]; then
      pass "AppStream date matches the release commit ($NION_RELEASE_DATE)"
    else
      failmsg "AppStream date $NION_RELEASE_DATE does not match the release commit date $release_commit_date"
    fi
  else
    warn "no release tag and not a tagged CI build; AppStream date $NION_RELEASE_DATE is not verified against a release commit"
  fi
else
  warn 'no git repository; AppStream date not verified against a release commit'
fi
if [[ "$NION_RELEASE_STATUS" == 'Stable' ]]; then
  grep -Fq "Stable release: $VERSION" README.md && pass 'README stable version' || failmsg 'README stable version mismatch'
else
  grep -Fq "Current development: $VERSION" README.md && pass 'README development version' || failmsg 'README development version mismatch'
fi
grep -q '<project_license>GPL-3.0-or-later</project_license>' data/io.github.jeannesbryan.Nion.metainfo.xml.in && pass 'AppStream project license' || failmsg 'AppStream project license missing'
[[ -s LICENSE ]] && pass 'LICENSE present' || failmsg 'LICENSE missing'
[[ -s .gitignore ]] && pass '.gitignore present' || failmsg '.gitignore missing'
if [[ "$NION_RELEASE_STATUS" == 'Stable' ]]; then
  [[ "$NION_APPSTREAM_RELEASE_TYPE" == 'stable' ]] && pass 'stable release metadata aligned' || failmsg 'Stable release requires stable AppStream type'
else
  [[ "$NION_APPSTREAM_RELEASE_TYPE" == 'development' ]] && pass 'development release metadata aligned' || failmsg 'Development release requires development AppStream type'
fi
[[ -s BUILDING.md && -s TESTING.md && -s PRIVACY.md ]] && pass 'core documentation present' || failmsg 'core documentation missing'

printf '\n== Script/XML sanity ==\n'
for script in scripts/*.sh packaging/AppRun; do
  if bash -n "$script"; then
    pass "shell syntax: $script"
  else
    failmsg "shell syntax: $script"
  fi
done
if python3 - "$VERSION" "$NION_APPSTREAM_RELEASE_TYPE" "$NION_RELEASE_DATE" <<'PY' >/dev/null 2>&1
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
version, release_type, release_date = sys.argv[1:]
text = Path('data/io.github.jeannesbryan.Nion.metainfo.xml.in').read_text()
text = text.replace('@NION_VERSION@', version).replace('@APPSTREAM_RELEASE_TYPE@', release_type)
text = text.replace('@RELEASE_DATE@', release_date)
leftover = re.findall(r'@[A-Z_]+@', text)
if leftover:
    raise SystemExit(f'unsubstituted placeholders: {sorted(set(leftover))}')
root = ET.fromstring(text)
release = root.find("./releases/release[@version='%s']" % version)
if release is None or release.get('date') != release_date:
    raise SystemExit('template release entry does not carry the manifest date')
ET.parse('data/nion.gresource.xml')
PY
then
  pass 'XML/templates parse'
else
  failmsg 'XML/template parse failed'
fi

printf '\n== Privacy/fail-closed invariants ==\n'
# Look for a real control-port configuration (directive with a value, CLI flag,
# or auth directive). The bare word also appears in the bridge validator's
# blocklist of forbidden torrc keywords, which is not a control-port surface.
if grep -REqs --exclude='*.md' --exclude='release-preflight.sh' --exclude='test-*.sh' --exclude='bridge.c' \
     'ControlPort [0-9a-zA-Z]|--ControlPort|HashedControlPassword|CookieAuthentication' src scripts packaging; then
  failmsg 'unexpected Tor ControlPort code remains'
else
  pass 'no Tor ControlPort runtime code'
fi
grep -rq 'WEBKIT_NETWORK_PROXY_MODE_CUSTOM' src && pass 'WebKit custom proxy mode present' || failmsg 'custom proxy mode missing'
grep -rq 'socks://127.0.0.1:9' src && pass 'dead SOCKS proxy on Tor failure present' || failmsg 'dead proxy fail-closed guard missing'
grep -rq 'TOR OFFLINE — navigation blocked' src && pass 'policy-level offline navigation block present' || failmsg 'offline navigation policy guard missing'
grep -rq 'ClientRejectInternalAddresses 1' src && pass 'Tor internal-address rejection present' || failmsg 'Tor internal-address rejection missing'
grep -rq 'ClientDNSRejectInternalAddresses 1' src && pass 'Tor DNS internal-address rejection present' || failmsg 'Tor DNS internal-address rejection missing'
grep -rq 'webkit_settings_set_enable_webrtc(settings, FALSE)' src && pass 'WebRTC disabled' || failmsg 'WebRTC hardening missing'

printf '\n== Profile resilience / 1.2 regressions ==\n'
grep -rq 'nion_quarantine_profile_file' src && pass 'profile quarantine path present' || failmsg 'profile quarantine missing'
grep -rq 'NION_MAX_SESSION_FILE_BYTES' src && pass 'session size bound present' || failmsg 'session size bound missing'
grep -rq 'NION_MAX_DOWNLOAD_HISTORY 500' src && pass 'download history bound present' || failmsg 'download history bound missing'
grep -rq 'SQLite header' src && pass 'cookie SQLite sanity check present' || failmsg 'cookie DB sanity check missing'
for test in \
  scripts/test-zoom-stage3.sh \
  scripts/test-site-info-stage4.sh \
  scripts/test-downloads-stage5.sh \
  scripts/test-bookmark-search-stage6.sh \
  scripts/test-pinned-tabs-stage1.sh \
  scripts/test-private-window-stage2.sh \
  scripts/test-private-downloads-stage3.sh \
  scripts/test-private-session-audit-stage4.sh \
  scripts/test-new-window-related-view.sh \
  scripts/test-context-menu-ownership.sh \
  scripts/test-context-menu-gtk4-signature.sh \
  scripts/test-docs-stage5.sh \
  scripts/test-site-controls-stage1.sh \
  scripts/test-recovery-data-stage2.sh \
  scripts/test-hardening-stage3.sh \
  scripts/test-content-blocking-stage1.sh \
  scripts/test-tracking-media-stage2.sh \
  scripts/test-hardening-stage3-1.5.0.sh \
  scripts/test-site-info-width-fix.sh \
  scripts/test-web-process-recovery-1.6.0.sh \
  scripts/test-forget-site-1.6.0.sh \
  scripts/test-hardening-1.6.0.sh \
  scripts/test-security-levels-stage1.sh \
  scripts/test-escape-guards-stage2.sh \
  scripts/test-hardening-stage3-2.1.0.sh \
  scripts/test-hardening-stage3-2.2.0.sh \
  scripts/test-release-date-stage1.sh \
  scripts/test-safer-http-js-stage1.sh \
  scripts/test-reader-prefs-stage1.sh \
  scripts/test-navigation-stage1.sh \
  scripts/test-netscape-import-stage1.sh \
  scripts/test-scroll-memory-stage1.sh \
  scripts/test-link-preview-stage1.sh \
  scripts/test-tab-groups-stage1.sh \
  scripts/test-onion-auth-stage1.sh \
  scripts/test-bridges-stage1.sh; do
  if "$test" >/dev/null; then pass "$(basename "$test")"; else failmsg "$(basename "$test") failed"; fi
done

printf '\n== Bundled Tor ==\n'
if [[ -x runtime/tor/tor ]]; then
  tor_version="$(runtime/tor/tor --version 2>&1 | head -n1 || true)"
  if [[ "$tor_version" == *"$NION_TOR_DAEMON_VERSION"* ]]; then
    pass "$tor_version"
  else
    failmsg "unexpected bundled Tor: ${tor_version:-no output}; manifest expects $NION_TOR_DAEMON_VERSION"
  fi
  if [[ -f runtime/tor/MANIFEST.ini ]] && \
     grep -Fqx "tor-browser-version=$NION_TOR_BROWSER_VERSION" runtime/tor/MANIFEST.ini && \
     grep -Fqx "tor-version=$NION_TOR_DAEMON_VERSION" runtime/tor/MANIFEST.ini && \
     grep -Fqx "runtime-layout=$NION_TOR_RUNTIME_LAYOUT" runtime/tor/MANIFEST.ini; then
    pass 'bundled Tor MANIFEST.ini matches canonical release manifest'
  else
    failmsg 'bundled Tor MANIFEST.ini does not match canonical release manifest'
  fi
else
  warn 'Tor runtime not prepared yet; run ./scripts/fetch-tor-runtime.sh'
fi

printf '\n== Build-host dependency provenance ==\n'
if command -v pkg-config >/dev/null 2>&1 && pkg-config --exists gtk4 webkitgtk-6.0 glib-2.0; then
  host_gtk="$(pkg-config --modversion gtk4)"
  host_webkit="$(pkg-config --modversion webkitgtk-6.0)"
  host_glib="$(pkg-config --modversion glib-2.0)"
  printf 'INFO  host GTK=%s (stable baseline %s)\n' "$host_gtk" "$NION_GTK_TESTED_VERSION"
  printf 'INFO  host WebKitGTK=%s (stable baseline %s)\n' "$host_webkit" "$NION_WEBKITGTK_TESTED_VERSION"
  printf 'INFO  host GLib=%s (stable baseline %s)\n' "$host_glib" "$NION_GLIB_TESTED_VERSION"
else
  warn 'GTK/WebKitGTK/GLib pkg-config metadata unavailable; build host versions not checked'
fi

printf '\n== Native build ==\n'
if [[ -x build/nion ]]; then
  if ldd build/nion 2>/dev/null | grep -q 'not found'; then
    failmsg 'native binary has unresolved libraries'
    ldd build/nion | grep 'not found' >&2 || true
  else
    pass 'native binary has no unresolved ldd dependencies'
  fi
else
  warn 'build/nion not present; run ./scripts/run-dev.sh or meson compile first'
fi

printf '\n== AppImage ==\n'
appimage="dist/$NION_APPIMAGE_BASENAME"
if [[ -x "$appimage" ]]; then
  if ./scripts/test-appimage.sh "$appimage"; then
    pass 'AppImage diagnostic/profile replacement test'
  else
    failmsg 'AppImage test failed'
  fi
else
  warn "$appimage not built yet; run ./scripts/build-appimage.sh"
fi

printf '\n== C library compatibility floor ==\n'
[[ -n "$NION_GLIBC_FLOOR" ]] && pass "supported glibc floor from manifest: $NION_GLIBC_FLOOR" || failmsg 'glibc floor missing from the release manifest'
if [[ -x "$appimage" ]]; then
  # Report the checker's own output rather than asserting a cause here: a
  # non-zero exit can mean "above the floor" or "could not read the artifact",
  # and a fixed message would name the wrong one.
  if glibc_output="$(./scripts/check-glibc-floor.sh "$appimage" --list 2>&1)"; then
    pass "AppImage requires no glibc newer than $NION_GLIBC_FLOOR"
  else
    failmsg "glibc floor check failed for $appimage"
    printf '%s\n' "$glibc_output" >&2
  fi
else
  warn 'AppImage not built yet; glibc floor not verified against an artifact'
fi

printf '\n== Cross-distribution container smoke test ==\n'
if [[ ! -x "$appimage" ]]; then
  if [[ "${NION_REQUIRE_CONTAINER_TEST:-0}" == '1' ]]; then
    failmsg "$appimage missing; container smoke test cannot run"
  else
    warn 'AppImage not built yet; container smoke test skipped'
  fi
elif command -v podman >/dev/null 2>&1 || command -v docker >/dev/null 2>&1; then
  if ./scripts/test-appimage-containers.sh "$appimage"; then
    pass 'AppImage runs on the supported distribution containers'
  else
    failmsg 'AppImage container smoke test failed'
  fi
elif [[ "${NION_REQUIRE_CONTAINER_TEST:-0}" == '1' ]]; then
  failmsg 'a container engine (podman or docker) is required but was not found'
else
  warn 'podman/docker unavailable; container smoke test skipped (NION_REQUIRE_CONTAINER_TEST=1 makes this fatal)'
fi

printf '\n== Existing profile permissions ==\n'
for dir in "${XDG_DATA_HOME:-$HOME/.local/share}/nion" \
           "${XDG_CONFIG_HOME:-$HOME/.config}/nion" \
           "${XDG_CACHE_HOME:-$HOME/.cache}/nion"; do
  if [[ -d "$dir" ]]; then
    mode="$(stat -c '%a' "$dir" 2>/dev/null || true)"
    if [[ "$mode" == '700' ]]; then
      pass "$dir mode 700"
    else
      warn "$dir mode is ${mode:-unknown}; NiOn $VERSION will attempt to normalize it to 700 on start"
    fi
  fi
done

printf '\n'
if (( fail )); then
  echo 'RELEASE PREFLIGHT: FAIL'
  exit 1
fi
echo 'RELEASE PREFLIGHT: PASS'
echo 'Continue with the runtime scenarios in TESTING.md; preflight does not replace live Tor/privacy testing.'
