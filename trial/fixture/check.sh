#!/bin/bash
# check.sh TRIAL: build a small MinGW program with known answers and compare
set -eu
here=$(cd "$(dirname "$0")" && pwd); trial=$(realpath "$1"); t=$(mktemp -d); cc=x86_64-w64-mingw32-g++
$cc -O2 -c "$here/base.cpp" -o "$t/base.o"; $cc -O3 -mavx2 -c "$here/fast.cpp" -o "$t/fast.o"
$cc -static "$t/base.o" "$t/fast.o" -o "$t/known.exe"
"$trial" -l "$t/known.exe" > "$t/out"; bad=0
want() { # level, symbol pattern
    a=$(x86_64-w64-mingw32-nm "$t/known.exe" | awk -v s="$2" '$3 ~ s && $2 ~ /[Tt]/ {print substr($1, 9); exit}')
    a=$(printf '%x' $((0x$a - 0x40000000)))
    got=$(awk -v a="$a" '$1 ~ /^L/ && $3 == a {print $1; exit}' "$t/out")
    [ "$got" = "$1" ] || { echo "$2: want $1, got ${got:-nothing}"; bad=1; }
}
want L4 'avx_direct'; want L4 '^_Z8avx_late'; want L4 '^_GLOBAL__sub_I'   # used with no check, or a check that comes too late
want L2 '^_Z9avx_table'                                                    # through a pointer table, undecided
want L1 '^_Z11avx_checked'; want L1 '^_Z8avx_disp'; want L0 '^_Z4seed'     # checked, checked, inlined and unused
want L1 '^_Z10avx_switch'; want L1 '^_Z8avx_bits'                         # behind a switch or own bit numbers that only a check sets
[ $bad = 0 ] && echo "all 9 as expected"; exit $bad
