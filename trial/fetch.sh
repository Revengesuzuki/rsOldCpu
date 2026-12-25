#!/bin/bash
# fetch.sh DIR PACKAGE...: download Windows x64 wheels from PyPI and unpack them, one folder per package
set -u
out=$1; shift; mkdir -p "$out/dl"
for p in "$@"; do
    d=$(echo "$p" | tr '=' '-'); [ -d "$out/$d" ] && continue
    for py in 313 312 311 310 39 38 37; do
        pip download -q --no-deps --only-binary=:all: --platform win_amd64 --python-version $py -d "$out/dl/$d" "$p" >/dev/null 2>&1 && break
    done
    f=$(ls "$out/dl/$d"/*.whl 2>/dev/null | head -1); [ -z "$f" ] && { echo "no wheel: $p"; continue; }
    mkdir -p "$out/$d"; unzip -qo "$f" -d "$out/$d"
done
