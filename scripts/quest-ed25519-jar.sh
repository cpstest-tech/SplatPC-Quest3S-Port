#!/usr/bin/env bash
set -euo pipefail

dir=${1:?Specify a dependency cache directory}
mkdir -p "$dir"
jar=$dir/bcprov-jdk15to18-1.87.jar
checksum=0f1ae1e90adbdf1804f53c5bd3b5e43085ae367c0bd82f1035911a810d9e796d
if ! sha256sum --check --status <<< "$checksum  $jar"; then
    partial=$(mktemp "$dir/.bcprov.XXXXXX")
    trap 'rm -f -- "$partial"' EXIT
    curl --fail --silent --show-error --location --retry 3 \
        https://repo.maven.apache.org/maven2/org/bouncycastle/bcprov-jdk15to18/1.87/bcprov-jdk15to18-1.87.jar \
        -o "$partial"
    sha256sum --check --status <<< "$checksum  $partial"
    mv -f -- "$partial" "$jar"
fi
realpath -- "$jar"
