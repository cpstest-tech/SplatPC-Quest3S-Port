#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$repo"
tag=${BUILDER_RELEASE_TAG:-}
out=$repo/build/macos-builder
app="$out/SplatPC Builder.app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"

scripts/bundle-host-recompiler.sh
flags="-s -w"
if [[ -n $tag ]]; then
    flags+=" -X splatpc-builder/engine.ReleaseTag=$tag"
fi
(
    cd Builder
    for arch in amd64 arm64; do
        GOOS=darwin GOARCH=$arch CGO_ENABLED=1 MACOSX_DEPLOYMENT_TARGET=11.0 \
            go build -trimpath -ldflags="$flags" -o "$out/builder-$arch" .
    done
)
lipo -create "$out/builder-amd64" "$out/builder-arm64" -output "$app/Contents/MacOS/SplatPC-Builder"
lipo -verify_arch x86_64 arm64 "$app/Contents/MacOS/SplatPC-Builder"
version=${tag#v}
version=${version:-0.0.1}
python3 - "$app/Contents/Info.plist" "$version" <<'PY'
import plistlib
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(plistlib.dumps({
    "CFBundleIdentifier": "com.splatpc.builder",
    "CFBundleName": "SplatPC Builder",
    "CFBundleExecutable": "SplatPC-Builder",
    "CFBundlePackageType": "APPL",
    "CFBundleVersion": sys.argv[2],
    "CFBundleShortVersionString": sys.argv[2],
    "LSMinimumSystemVersion": "11.0",
    "NSHighResolutionCapable": True,
}))
PY
codesign --force --sign - "$app"
codesign --verify "$app"
image="$out/image"
mkdir -p "$image"
ditto "$app" "$image/SplatPC Builder.app"
hdiutil create -ov -format UDZO -volname "SplatPC Builder" -srcfolder "$image" "$repo/SplatPC-Builder-macOS.dmg"
