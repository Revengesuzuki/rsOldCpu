#!/bin/bash
# run.sh TRIAL PACKAGES_DIR RESULTS_DIR: one result file per binary, files over 60 MB are skipped
set -u
export trial=$(realpath "$1") out=$3; mkdir -p "$out"; out=$(realpath "$out"); rm -f "$out"/out_*.txt "$out"/failed.log
one() { # one process per file, so a crash loses one file and is logged
    r=$(ST=1 timeout 400 "$trial" -l --allow=SSE3,CX16 "$1") || { echo "$1" >> "$out/failed.log"; return; }
    printf '@@ %s\n%s\n' "$1" "$r" > "$out/out_$(echo "$1" | md5sum | cut -c1-16).txt"
}
export -f one; cd "$2" || exit 2
find . -mindepth 2 -type f \( -name '*.pyd' -o -name '*.dll' -o -name '*.exe' -o -name '*.node' \) -not -path './dl/*' -size -60M \
    -printf '%s %P\0' | sort -zrn | cut -zd' ' -f2- | xargs -0 -P"$(nproc)" -I{} bash -c 'one "$1"' _ {}
[ -f "$out/failed.log" ] && { echo "failed files:"; cat "$out/failed.log"; exit 2; }
exit 0
