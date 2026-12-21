#!/bin/sh
# Run test programs against an AddressSanitizer runtime with value pooling
# off (-DPERLC_NO_POOL), so a use-after-free or double free of a
# PerlValue/PerlArray is reported. Prints one line per program with an ASan
# error. Usage: tools/asan_sweep.sh [OUTDIR] [tests/*.pl ...]
# (ASLR must be off on this kernel for the sanitizer runtime: setarch -R.)
here=$(cd "$(dirname "$0")/.." && pwd)
out=${1:-$(mktemp -d)}; shift 2>/dev/null
mkdir -p "$out/obj"
cflags="-g -O1 -fsanitize=address -fno-omit-frame-pointer -DPERLC_NO_POOL -Wno-atomic-alignment -march=native"
for f in runtime mini-gmp native_stdlib; do
    [ "$out/obj/$f.o" -nt "$here/src/$f.c" ] ||
        clang-22 $cflags -c "$here/src/$f.c" -o "$out/obj/$f.o" || exit 1
done
[ $# -gt 0 ] || set -- "$here"/tests/*.pl
for t in "$@"; do
    b=$(basename "$t" .pl)
    case "$b" in dbi_*|xs_ffi*) continue ;; esac
    if ! "$here/perlc" --emit-ir "$t" -o "$out/$b.ll" >/dev/null 2>&1; then continue; fi
    clang-22 -fsanitize=address -Wno-override-module -rdynamic "$out/$b.ll" \
        "$out/obj/runtime.o" "$out/obj/mini-gmp.o" "$out/obj/native_stdlib.o" \
        -o "$out/$b" -lm -lpcre2-8 -lsqlite3 -latomic -ldl -lcrypto -lz >/dev/null 2>&1 || continue
    in=/dev/null; [ -f "${t%.pl}.stdin" ] && in="${t%.pl}.stdin"
    (cd "$here" && ASAN_OPTIONS=detect_leaks=0:abort_on_error=0 timeout 60 \
        setarch -R "$out/$b" < "$in" > "$out/$b.out" 2>&1)
    if grep -q "ERROR: AddressSanitizer" "$out/$b.out"; then
        echo "ASAN $b: $(grep -m1 'ERROR: AddressSanitizer' "$out/$b.out" | sed 's/.*AddressSanitizer: //')"
    fi
    rm -f "$out/$b" "$out/$b.ll"
done
