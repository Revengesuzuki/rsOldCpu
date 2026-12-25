#!/bin/bash
# run.sh TRIAL PACKAGES_DIR RESULTS_DIR: one result file per package folder, files over 60 MB are skipped
set -u
trial=$(realpath "$1"); in=$2; out=$3; mkdir -p "$out"; rm -f "$out"/out_*.txt "$out"/failed.log
for d in "$in"/*/; do
    n=$(basename "$d"); [ "$n" = dl ] && continue
    # one process per file, so a crash loses one file and is logged
    find "$d" -type f \( -name '*.pyd' -o -name '*.dll' -o -name '*.exe' -o -name '*.node' \) -size -60M -print0 |
        while IFS= read -r -d '' f; do
            timeout 400 "$trial" -l --allow=SSE3,CX16 "$f" >> "$out/out_$n.txt" || echo "$f" >> "$out/failed.log"
        done
done
[ -f "$out/failed.log" ] && { echo "failed files:"; cat "$out/failed.log"; exit 2; }
exit 0
