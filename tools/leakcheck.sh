#!/bin/sh
# Leak check a Perl program: compile it with perlc, link it against the
# runtime built from source with AddressSanitizer/LeakSanitizer and
# -DPERLC_NO_POOL (no PerlValue/PerlArray pooling), run it, and print the
# LeakSanitizer report. Usage: tools/leakcheck.sh prog.pl [args...]
# ASLR must be off on this kernel for the sanitizer runtime (setarch -R).
set -e
here=$(cd "$(dirname "$0")/.." && pwd)
prog=$1; shift
out=${LEAKCHECK_OUT:-$(mktemp -d)}
mkdir -p "$out"
"$here/perlc" -g --emit-ir "$prog" -o "$out/prog.ll" >/dev/null 2>&1
clang-22 -g -O1 -fsanitize=address -fno-omit-frame-pointer -DPERLC_NO_POOL \
    -Wno-override-module -Wno-atomic-alignment -rdynamic -march=native \
    "$out/prog.ll" "$here/src/runtime.c" "$here/src/mini-gmp.c" "$here/src/native_stdlib.c" \
    -o "$out/prog" -lm -lpcre2-8 -lsqlite3 -latomic -ldl -lcrypto -lz 2>"$out/build.log" ||
    { cat "$out/build.log"; exit 1; }
ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=1:abort_on_error=0:fast_unwind_on_malloc=0} \
    setarch -R "$out/prog" "$@"
