#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$repo"
output=$repo/SplatQuest-Builder-x86_64.AppImage
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
appdir=$work/AppDir
mkdir -p "$appdir/usr/bin" "$appdir/usr/share/icons/hicolor/128x128/apps"

python3 scripts/integrity.py --make "${BUILDER_RELEASE_TAG:-}"
scripts/bundle-host-recompiler.sh
flags='-s -w'
if [[ -n ${BUILDER_RELEASE_TAG:-} ]]; then
    flags+=" -X splatquest-builder/engine.ReleaseTag=$BUILDER_RELEASE_TAG"
fi
(
    cd Builder
    go build -trimpath -ldflags="$flags" -o "$appdir/usr/bin/splatquest-builder-wayland" .
    go build -tags x11 -trimpath -ldflags="$flags" -o "$appdir/usr/bin/splatquest-builder-x11" .
)

# Check both entry points and the recompiler embedded in the Go binaries.
for executable in "$appdir"/usr/bin/* "$repo/build/host-recompiler/bin/rebrewu"; do
    versions=$(readelf --version-info "$executable")
    newest=$(grep -oE 'GLIBC_[0-9]+(\.[0-9]+)+' <<< "$versions" | sort -V | tail -n 1)
    if [[ $(printf 'GLIBC_2.35\n%s\n' "$newest" | sort -V | tail -n 1) != GLIBC_2.35 ]]; then
        echo "$executable needs $newest; the AppImage baseline is GLIBC_2.35" >&2
        exit 1
    fi
done
x11_libraries=$(readelf -d "$appdir/usr/bin/splatquest-builder-x11")
if grep -q 'Shared library: \[libwayland' <<< "$x11_libraries"; then
    echo 'The X11 binary must start on systems without Wayland libraries.' >&2
    exit 1
fi

cat > "$appdir/AppRun" <<'EOF'
#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
bin=$here/usr/bin
backend=${FYNE_PLATFORM:-}
if [ "$backend" = x11 ] || { [ "$backend" != wayland ] &&
   { [ "${XDG_SESSION_TYPE:-}" = x11 ] || [ -z "${WAYLAND_DISPLAY:-}${WAYLAND_SOCKET:-}" ]; }; }; then
    export FYNE_PLATFORM=x11
    exec "$bin/splatquest-builder-x11" "$@"
fi
exec "$bin/splatquest-builder-wayland" "$@"
EOF
chmod +x "$appdir/AppRun"
cat > "$appdir/splatquest-builder.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=SplatQuest Builder
Exec=AppRun
Icon=splatquest-builder
Comment=Prepares Splatoon for the Meta Quest
Categories=Game;Utility;
Terminal=false
StartupNotify=true
EOF
cp Builder/ui/icon.png "$appdir/splatquest-builder.png"
cp Builder/ui/icon.png "$appdir/.DirIcon"
cp Builder/ui/icon.png "$appdir/usr/share/icons/hicolor/128x128/apps/splatquest-builder.png"
mkdir -p "$appdir/usr/share/doc/splatquest-builder"
cp -R LICENSE.txt LICENSES "$appdir/usr/share/doc/splatquest-builder/"

curl --fail --silent --show-error --location --retry 3 \
    https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage \
    -o "$work/appimagetool"
curl --fail --silent --show-error --location --retry 3 \
    https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 \
    -o "$work/runtime-x86_64"
sha256sum --check --status <<EOF
ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0  $work/appimagetool
2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d  $work/runtime-x86_64
EOF
chmod +x "$work/appimagetool"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$work/appimagetool" -n \
    --runtime-file "$work/runtime-x86_64" "$appdir" "$output"
chmod +x "$output"
