#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
source "$ROOT/scripts/manifest.sh"

VERSION="$NION_VERSION"
ARCH_RAW="$(uname -m)"
case "$ARCH_RAW" in
  x86_64|amd64) ARCH=x86_64 ;;
  *) echo "NiOn $VERSION AppImage currently targets x86_64; got $ARCH_RAW" >&2; exit 2 ;;
esac
[[ "$ARCH" == "$NION_APPIMAGE_ARCH" ]] || { echo "Manifest expects $NION_APPIMAGE_ARCH AppImage; host resolved to $ARCH" >&2; exit 2; }

for tool in meson pkg-config cc find ldd readelf cp; do
  command -v "$tool" >/dev/null || { echo "$tool is required" >&2; exit 1; }
done
pkg-config --exists "gtk4 >= $NION_GTK_MIN_VERSION" || { echo "gtk4 >= $NION_GTK_MIN_VERSION not found" >&2; exit 1; }
pkg-config --exists "webkitgtk-6.0 >= $NION_WEBKITGTK_MIN_VERSION" || { echo "webkitgtk-6.0 >= $NION_WEBKITGTK_MIN_VERSION not found" >&2; exit 1; }

# The minimum versions above are compatibility floors, not release-toolchain pins.
# Warn when the build host is outside the stable branches selected for this
# release so a development GTK/GLib stack is not bundled accidentally.
gtk_build_version="$(pkg-config --modversion gtk4)"
webkit_build_version="$(pkg-config --modversion webkitgtk-6.0)"
glib_build_version="$(pkg-config --modversion glib-2.0)"
gtk_stable_series="${NION_GTK_TESTED_VERSION%.*}"
webkit_stable_series="${NION_WEBKITGTK_TESTED_VERSION%.*}"
glib_stable_series="${NION_GLIB_TESTED_VERSION%.*}"
[[ "$gtk_build_version" == "$gtk_stable_series".* ]] || echo "WARNING: GTK $gtk_build_version is outside the preferred stable $gtk_stable_series.x release branch (baseline $NION_GTK_TESTED_VERSION)." >&2
[[ "$webkit_build_version" == "$webkit_stable_series".* ]] || echo "WARNING: WebKitGTK $webkit_build_version is outside the preferred stable $webkit_stable_series.x release branch (baseline $NION_WEBKITGTK_TESTED_VERSION)." >&2
[[ "$glib_build_version" == "$glib_stable_series".* ]] || echo "WARNING: GLib $glib_build_version is outside the preferred stable $glib_stable_series.x release branch (baseline $NION_GLIB_TESTED_VERSION)." >&2

# Always ask the verified fetcher to validate the canonical Tor bundle pin.
# It exits without downloading when runtime/tor already matches the manifest.
./scripts/fetch-tor-runtime.sh
# Normalize/validate the wrapper even when a runtime from an earlier NiOn
# checkout already exists (notably the 0.6.0 pre-hotfix wrapper).
./scripts/repair-tor-runtime.sh

BUILD="$ROOT/build-appimage"
APPDIR="$ROOT/NiOn.AppDir"
DIST="$ROOT/dist"
rm -rf "$BUILD" "$APPDIR"
mkdir -p "$DIST"

meson setup "$BUILD" "$ROOT" --buildtype=release --prefix=/usr
meson compile -C "$BUILD"
DESTDIR="$APPDIR" meson install -C "$BUILD"

mkdir -p "$APPDIR/usr/lib/nion" "$APPDIR/usr/lib/nion/webkit-exec" \
         "$APPDIR/usr/share/metainfo" "$APPDIR/usr/lib"

# Tor Expert Bundle + wrapper.
cp -a runtime/tor "$APPDIR/usr/lib/nion/tor"
# Debug-symbol trees are useful when developing Tor itself but are not runtime
# dependencies. Keeping them inside the AppImage increases size and previously
# caused a loader hazard when an overly broad LD_LIBRARY_PATH discovered them.
find "$APPDIR/usr/lib/nion/tor" -type d -name debug -prune -exec rm -rf {} + 2>/dev/null || true

# WebKit subprocesses are not ELF dependencies of the UI binary, so deploy
# them explicitly. Restrict discovery to webkitgtk-6.0 paths to avoid picking
# helpers from webkit2gtk-4.x on systems that have both installed.
WEBKIT_LIBDIR="$(pkg-config --variable=libdir webkitgtk-6.0)"
mapfile -t helper_candidates < <(
  find "$WEBKIT_LIBDIR" /usr/lib /usr/libexec -type f \
    \( -name WebKitWebProcess -o -name WebKitNetworkProcess -o -name WebKitGPUProcess \) \
    -path '*webkitgtk-6.0*' -perm -u+x 2>/dev/null | sort -u
)

web=""; net=""; gpu=""
for h in "${helper_candidates[@]}"; do
  case "$(basename "$h")" in
    WebKitWebProcess) [[ -z "$web" ]] && web="$h" ;;
    WebKitNetworkProcess) [[ -z "$net" ]] && net="$h" ;;
    WebKitGPUProcess) [[ -z "$gpu" ]] && gpu="$h" ;;
  esac
done
[[ -n "$web" && -n "$net" ]] || {
  echo "Could not locate WebKitGTK 6 WebKitWebProcess/WebKitNetworkProcess." >&2
  echo "Searched libdir: $WEBKIT_LIBDIR" >&2
  exit 1
}
helpers=("$web" "$net")
[[ -n "$gpu" ]] && helpers+=("$gpu")
for h in "${helpers[@]}"; do
  install -m755 "$h" "$APPDIR/usr/lib/nion/webkit-exec/$(basename "$h")"
done

# Build the portable subprocess path shim.
cc -shared -fPIC -O2 -Wall -Wextra -Werror \
  -o "$APPDIR/usr/lib/nion/libnion-execshim.so" packaging/nion-execshim.c -ldl

# Deploy linked user-space libraries for NiOn and WebKit helpers. Core glibc
# and graphics-driver libraries are intentionally left to the host.
elfs=("$APPDIR/usr/bin/nion" "$APPDIR/usr/lib/nion/libnion-execshim.so")
for h in "$APPDIR/usr/lib/nion/webkit-exec"/WebKit*Process; do [[ -f "$h" ]] && elfs+=("$h"); done
./scripts/deploy-elf-deps.sh "$APPDIR" "${elfs[@]}"

# WebKit data/resources are not necessarily ELF dependencies. Preserve the
# distro's webkitgtk-6.0 data directory when present (for example injected
# resources used by the subprocesses).
WEBKIT_DATADIR="$(pkg-config --variable=datadir webkitgtk-6.0 2>/dev/null || true)"
if [[ -n "$WEBKIT_DATADIR" && -d "$WEBKIT_DATADIR/webkitgtk-6.0" ]]; then
  mkdir -p "$APPDIR/usr/share"
  cp -a "$WEBKIT_DATADIR/webkitgtk-6.0" "$APPDIR/usr/share/"
fi

# GIO modules are loaded at runtime, not linked, so the TLS and proxy backends
# have to be shipped. The shipped set is closed and fixed on purpose.
#
# It used to be a glob over the host module directory, which made the artifact
# depend on optional packages the build machine happened to have installed: a
# host with gvfs shipped two extra modules plus their shared library, the
# ubuntu-24.04 CI runner did not, and the same tag produced artifacts that
# differed by about 160 KB compressed. There is no way to reproduce one from
# the other.
#
# gvfs is excluded deliberately: it backs remote virtual filesystems, which a
# Tor-only browser does not use, and no shipped binary links against it.
# Every module listed below is required. If the build host lacks one, the build
# stops: shipping a browser without a TLS backend is worse than not shipping.
GIO_MODULE_DIR="$(pkg-config --variable=giomoduledir gio-2.0 2>/dev/null || true)"
[[ -n "$GIO_MODULE_DIR" ]] || {
  echo "Could not resolve the GIO module directory (pkg-config --variable=giomoduledir gio-2.0)." >&2
  exit 1
}
GIO_MODULES=(
  libgiognutls.so      # gio-tls-backend: the TLS implementation for GIO
  libgiolibproxy.so    # gio-proxy-resolver: libproxy/environment proxy settings
  libgiognomeproxy.so  # gio-proxy-resolver: GNOME proxy settings
  libdconfsettings.so  # gsettings-backend: persistent GSettings storage
)
GIO_MODULES_OUT="$APPDIR/usr/lib/gio/modules"
rm -rf "$GIO_MODULES_OUT"
mkdir -p "$GIO_MODULES_OUT"
gio_elfs=()
gio_missing=()
for mod in "${GIO_MODULES[@]}"; do
  src="$GIO_MODULE_DIR/$mod"
  if [[ ! -f "$src" ]]; then
    gio_missing+=("$mod")
    continue
  fi
  install -m755 "$src" "$GIO_MODULES_OUT/$mod"
  gio_elfs+=("$GIO_MODULES_OUT/$mod")
done
if (( ${#gio_missing[@]} )); then
  echo "Missing required GIO modules in ${GIO_MODULE_DIR}:" >&2
  printf '  %s\n' "${gio_missing[@]}" >&2
  echo "These are shipped at runtime, so the build stops here instead of producing an artifact without a TLS or proxy backend." >&2
  exit 1
fi
./scripts/deploy-elf-deps.sh "$APPDIR" "${gio_elfs[@]}"
command -v gio-querymodules >/dev/null 2>&1 || {
  echo "gio-querymodules not found; cannot generate giomodule.cache for the shipped modules." >&2
  exit 1
}
gio-querymodules "$GIO_MODULES_OUT"
for mod in "${GIO_MODULES[@]}"; do
  if ! grep -q "^${mod}:" "$GIO_MODULES_OUT/giomodule.cache"; then
    echo "giomodule.cache does not list $mod; gio-querymodules produced:" >&2
    sed 's/^/  /' "$GIO_MODULES_OUT/giomodule.cache" >&2
    exit 1
  fi
done
# The shipped directory must contain exactly the declared modules plus the
# generated cache. Anything else means the closed set leaked again.
expected_gio=("${GIO_MODULES[@]}" giomodule.cache)
if ! diff -u <(printf '%s\n' "${expected_gio[@]}" | sort) \
             <(find "$GIO_MODULES_OUT" -maxdepth 1 -type f -printf '%f\n' | sort); then
  echo "Shipped GIO module set differs from the declared set (see diff above)." >&2
  exit 1
fi

# AppStream metadata is generated from the canonical manifest by Meson and
# already installed into the AppDir by `meson install`.
mkdir -p "$APPDIR/usr/share/doc/nion" "$APPDIR/usr/share/licenses/nion"
install -m644 LICENSE "$APPDIR/usr/share/licenses/nion/LICENSE"
install -m644 THIRD_PARTY_NOTICES.md "$APPDIR/usr/share/doc/nion/THIRD_PARTY_NOTICES.md"
install -m644 README.md "$APPDIR/usr/share/doc/nion/README.md"
rm -rf "$APPDIR/usr/share/doc/nion/release-manifest"
cp -a release/manifest "$APPDIR/usr/share/doc/nion/release-manifest"
cp packaging/AppRun "$APPDIR/AppRun"
chmod +x "$APPDIR/AppRun"
ln -sfn usr/share/applications/io.github.jeannesbryan.Nion.desktop \
  "$APPDIR/io.github.jeannesbryan.Nion.desktop"
ln -sfn usr/share/icons/hicolor/scalable/apps/io.github.jeannesbryan.Nion.svg \
  "$APPDIR/io.github.jeannesbryan.Nion.svg"
ln -sfn usr/share/icons/hicolor/scalable/apps/io.github.jeannesbryan.Nion.svg \
  "$APPDIR/.DirIcon"

# Save build provenance for troubleshooting without touching the user profile.
{
  echo "NiOn=$VERSION"
  echo "Architecture=$ARCH"
  echo "BuildDate=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "ReleaseStatus=$NION_RELEASE_STATUS"
  echo "Tor=$NION_TOR_DAEMON_VERSION"
  echo "TorBrowserExpertBundle=$NION_TOR_BROWSER_VERSION"
  echo "GTKMinimum=$NION_GTK_MIN_VERSION"
  echo "WebKitGTKMinimum=$NION_WEBKITGTK_MIN_VERSION"
  echo "GTKStableBaseline=$NION_GTK_TESTED_VERSION"
  echo "WebKitGTKStableBaseline=$NION_WEBKITGTK_TESTED_VERSION"
  echo "GLibStableBaseline=$NION_GLIB_TESTED_VERSION"
  echo "GTK=$(pkg-config --modversion gtk4)"
  echo "WebKitGTK=$(pkg-config --modversion webkitgtk-6.0)"
  echo "libsoup=$(pkg-config --modversion libsoup-3.0)"
  echo "GLib=$(pkg-config --modversion glib-2.0)"
  echo "WebKitWebProcessSource=$web"
  echo "WebKitNetworkProcessSource=$net"
  [[ -n "$gpu" ]] && echo "WebKitGPUProcessSource=$gpu"
} > "$APPDIR/usr/lib/nion/BUILD-INFO"

# Validate desktop/AppStream metadata when the build host provides validators.
if command -v desktop-file-validate >/dev/null 2>&1; then
  desktop-file-validate "$APPDIR/usr/share/applications/io.github.jeannesbryan.Nion.desktop"
fi

# The AppStream release date must come from the manifest, not from whatever the
# template or a stale build directory still says. The literal 2026-11-01 shipped
# unchanged in 2.3.14 and 2.3.15, and appstreamcli accepts any well-formed date,
# so "the validator passed" never proved this.
metainfo_file="$APPDIR/usr/share/metainfo/io.github.jeannesbryan.Nion.metainfo.xml"
if grep -q '@RELEASE_DATE@' "$metainfo_file"; then
  echo "AppStream release date placeholder was not substituted in $metainfo_file" >&2
  exit 2
fi
if ! grep -Fq "version=\"$VERSION\" date=\"$NION_RELEASE_DATE\"" "$metainfo_file"; then
  echo "AppStream release date is not the manifest date ($NION_RELEASE_DATE) for $VERSION:" >&2
  grep -F "<release version=\"$VERSION\"" "$metainfo_file" >&2 || echo "  (no <release> entry for $VERSION at all)" >&2
  echo "If this build directory was configured before RELEASE_DATE existed, run: meson setup build --reconfigure" >&2
  exit 2
fi

if command -v appstreamcli >/dev/null 2>&1; then
  appstreamcli validate "$metainfo_file"
fi

# Record the C library version the bundled libraries were actually built
# against, so AppRun can refuse to start on an older system with an explanation
# instead of a screenful of loader errors.
./scripts/check-glibc-floor.sh "$APPDIR" \
  --write-required "$APPDIR/usr/lib/nion/GLIBC-REQUIRED"
{
  printf 'GlibcFloor=%s\n' "$NION_GLIBC_FLOOR"
  printf 'GlibcRequired=%s\n' "$(tr -d '[:space:]' < "$APPDIR/usr/lib/nion/GLIBC-REQUIRED")"
} >> "$APPDIR/usr/lib/nion/BUILD-INFO"

# AppDir-level smoke test before creating SquashFS.
"$APPDIR/AppRun" --appimage-diagnose

APPIMAGETOOL="${APPIMAGETOOL:-}"
if [[ -z "$APPIMAGETOOL" ]]; then
  APPIMAGETOOL="$(./scripts/fetch-appimage-tools.sh | tail -n1)"
fi
[[ -x "$APPIMAGETOOL" ]] || { echo "appimagetool unavailable: $APPIMAGETOOL" >&2; exit 1; }

OUT="$DIST/$NION_APPIMAGE_BASENAME"
rm -f "$OUT"
# appimagetool itself can run without FUSE via APPIMAGE_EXTRACT_AND_RUN.
ARCH="$ARCH" VERSION="$VERSION" APPIMAGE_EXTRACT_AND_RUN=1 \
  "$APPIMAGETOOL" "$APPDIR" "$OUT"
chmod +x "$OUT"
(cd "$DIST" && sha256sum "$(basename "$OUT")" > "$(basename "$OUT").sha256")

# FUSE-independent packaged diagnostic. This proves the generated SquashFS can
# extract and its bundled loader paths resolve on the build host.
APPIMAGE_EXTRACT_AND_RUN=1 "$OUT" --appimage-diagnose

# Re-check the finished artifact (not just the AppDir): everything that ends up
# inside the SquashFS must stay within the supported glibc floor.
./scripts/check-glibc-floor.sh "$OUT"

printf '\nCreated:\n  %s\n  %s.sha256\n' "$OUT" "$OUT"
printf 'Profile remains outside AppImage at: %s/nion\n' "${XDG_DATA_HOME:-$HOME/.local/share}"
