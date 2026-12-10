#!/usr/bin/env bash
set -euo pipefail

dir=${1:?Specify a dependency cache directory}
mkdir -p "$dir"
jar=$dir/bcprov-jdk15to18-1.87.jar
checksum=0f1ae1e90adbdf1804f53c5bd3b5e43085ae367c0bd82f1035911a810d9e796d
path=org/bouncycastle/bcprov-jdk15to18/1.87/bcprov-jdk15to18-1.87.jar
if [[ ! -f $jar ]] || ! sha256sum --check --status <<< "$checksum  $jar"; then
    partial=$(mktemp "$dir/.bcprov.XXXXXX")
    trap 'rm -f -- "$partial"' EXIT
    # Maven Central rate-limits busy CI runners (HTTP 429): fall back to Google's mirror of it.
    for mirror in https://repo.maven.apache.org/maven2 https://maven-central.storage-download.googleapis.com/maven2; do
        if curl --fail --silent --show-error --location --retry 4 --retry-delay 10 "$mirror/$path" -o "$partial" &&
            sha256sum --check --status <<< "$checksum  $partial"; then
            mv -f -- "$partial" "$jar"
            break
        fi
    done
    sha256sum --check --status <<< "$checksum  $jar"
fi
realpath -- "$jar"
