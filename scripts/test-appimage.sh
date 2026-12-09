#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/scripts/manifest.sh"
APPIMAGE="${1:-$ROOT/dist/$NION_APPIMAGE_BASENAME}"
[[ -x "$APPIMAGE" ]] || { echo "AppImage not found/executable: $APPIMAGE" >&2; exit 1; }
# The extraction check below runs inside a temporary directory, so a relative
# path would stop working mid-test and report the wrong cause.
APPIMAGE="$(readlink -f "$APPIMAGE")"

echo "== Packaged diagnostics =="
APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGE" --appimage-diagnose

echo
echo "== Persistent-profile path test =="
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP" "${GIO_EXTRACT:-}"' EXIT
cp "$APPIMAGE" "$TMP/NiOn-old.AppImage"
cp "$APPIMAGE" "$TMP/NiOn-new.AppImage"
chmod +x "$TMP"/*.AppImage
mkdir -p "$TMP/home/.local/share/nion"
printf 'NiOn profile replacement sentinel\n' > "$TMP/home/.local/share/nion/.replacement-test"
p1="$(HOME="$TMP/home" APPIMAGE_EXTRACT_AND_RUN=1 "$TMP/NiOn-old.AppImage" --appimage-diagnose | awk -F= '/^Profile=/{print $2}')"
p2="$(HOME="$TMP/home" APPIMAGE_EXTRACT_AND_RUN=1 "$TMP/NiOn-new.AppImage" --appimage-diagnose | awk -F= '/^Profile=/{print $2}')"
[[ "$p1" == "$p2" && "$p1" == "$TMP/home/.local/share/nion" && -f "$TMP/home/.local/share/nion/.replacement-test" ]] || {
  echo "FAIL profile path changed across AppImage replacement: '$p1' vs '$p2'" >&2
  exit 1
}
echo "PASS profile path is version-independent and existing profile data survived replacement: $p1"

echo
echo "== GIO runtime modules =="
# The shipped module set is a contract, not a detail: the build declares it in
# scripts/build-appimage.sh and this test holds the built artifact to it. A
# missing module means a missing TLS or proxy backend; an extra module means the
# artifact is derived from whatever the build host had installed, which is how
# the same tag produced two different AppImages (gvfs on a desktop host, none on
# the CI runner).
GIO_EXPECTED=(libdconfsettings.so libgiognomeproxy.so libgiognutls.so libgiolibproxy.so)
GIO_EXTRACT="$(mktemp -d)"
if ! ( cd "$GIO_EXTRACT" && "$APPIMAGE" --appimage-extract >/dev/null ); then
  echo "FAIL could not extract the AppImage to inspect its GIO modules" >&2
  exit 1
fi
GIO_DIR="$GIO_EXTRACT/squashfs-root/usr/lib/gio/modules"
[[ -d "$GIO_DIR" ]] || { echo "FAIL no GIO module directory in the artifact: $GIO_DIR" >&2; exit 1; }

mapfile -t gio_shipped < <(find "$GIO_DIR" -maxdepth 1 -type f -printf '%f\n' | sort)
expected_sorted="$(printf '%s\n' "${GIO_EXPECTED[@]}" giomodule.cache | sort)"
shipped_sorted="$(printf '%s\n' "${gio_shipped[@]}")"
if [[ "$expected_sorted" != "$shipped_sorted" ]]; then
  echo "FAIL shipped GIO modules are not the declared set" >&2
  diff -u <(printf '%s\n' "$expected_sorted") <(printf '%s\n' "$shipped_sorted") >&2 || true
  exit 1
fi
echo "PASS shipped GIO module set is exactly: ${GIO_EXPECTED[*]}"

declare -A gio_kind=(
  [libgiognutls.so]='gio-tls-backend'
  [libgiolibproxy.so]='gio-proxy-resolver'
  [libgiognomeproxy.so]='gio-proxy-resolver'
  [libdconfsettings.so]='gsettings-backend'
)
for mod in "${GIO_EXPECTED[@]}"; do
  entry="$(grep "^${mod}:" "$GIO_DIR/giomodule.cache" || true)"
  [[ -n "$entry" ]] || { echo "FAIL giomodule.cache has no entry for $mod" >&2; exit 1; }
  [[ "$entry" == *"${gio_kind[$mod]}"* ]] || {
    echo "FAIL cache entry for $mod does not provide ${gio_kind[$mod]}: $entry" >&2
    exit 1
  }
done
echo "PASS giomodule.cache maps every shipped module to the backend kind it provides"

if ! python3 - "$GIO_DIR" "${GIO_EXPECTED[@]}" <<'PY'
import ctypes, os, sys
module_dir, names = sys.argv[1], sys.argv[2:]
bad = []
for name in names:
    try:
        ctypes.CDLL(os.path.join(module_dir, name), mode=os.RTLD_NOW | os.RTLD_LOCAL)
    except OSError as exc:
        bad.append(f"{name}: {exc}")
if bad:
    print("FAIL shipped GIO modules that could not be loaded:", file=sys.stderr)
    for item in bad:
        print(f"  {item}", file=sys.stderr)
    sys.exit(1)
print(f"PASS every shipped GIO module loads: {len(names)}")
PY
then
  exit 1
fi

for mod in "${GIO_EXPECTED[@]}"; do
  unresolved="$(ldd -r "$GIO_DIR/$mod" 2>&1 | grep -i 'undefined symbol\|not found' || true)"
  [[ -z "$unresolved" ]] || {
    echo "FAIL unresolved dependencies in $mod:" >&2
    printf '%s\n' "$unresolved" >&2
    exit 1
  }
done
echo "PASS shipped GIO modules resolve all their dependencies"

echo
echo "For GUI/Tor validation now run the AppImage normally, then in another terminal:"
echo "  ./scripts/audit-network.sh 30"
