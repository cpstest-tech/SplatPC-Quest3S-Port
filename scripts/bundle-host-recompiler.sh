#!/usr/bin/env bash
set -euo pipefail

repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cd "$repo"
build=$repo/build/host-recompiler
mkdir -p "$build"
flags=(-G Ninja -DCMAKE_BUILD_TYPE=Release)
exe=rebrewu
python=python3
case $(uname -s) in
    MINGW*|MSYS*)
        exe=rebrewu.exe
        python=python
        zlib=$build/zlib
        curl --fail --silent --show-error --location --retry 3 \
            https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz \
            -o "$build/zlib.tar.gz"
        sha256sum --check --status <<< "9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23  $build/zlib.tar.gz"
        mkdir -p "$zlib/source"
        tar -xzf "$build/zlib.tar.gz" -C "$zlib/source" --strip-components=1
        cmake -S "$zlib/source" -B "$zlib/build" "${flags[@]}" -DZLIB_BUILD_EXAMPLES=OFF \
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5 "-DCMAKE_INSTALL_PREFIX=$zlib/install"
        cmake --build "$zlib/build" --parallel 3 --target install
        flags+=("-DZLIB_INCLUDE_DIR=$zlib/install/include" "-DZLIB_LIBRARY=$zlib/install/lib/libzlibstatic.a"
            -DCMAKE_EXE_LINKER_FLAGS=-static)
        ;;
    Darwin) flags+=("-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64") ;;
esac
cmake -S recompiler -B "$build" "${flags[@]}"
cmake --build "$build" --parallel 3 --target rebrewu
"$build/bin/$exe" version
"$build/bin/$exe" manifest verify --manifest Manifest/Gambit_v288.manifest
bundle_args=(--recompiler "$build/bin/$exe")
if [[ -n ${QUEST_UPDATE_PUBLIC_KEY_FILE:-} ]]; then
    bundle_args+=(--quest-update-key "$QUEST_UPDATE_PUBLIC_KEY_FILE")
fi
"$python" scripts/bundle_builder_assets.py "${bundle_args[@]}"
