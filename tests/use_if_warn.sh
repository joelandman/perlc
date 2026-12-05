#!/bin/bash
# MVP #4: a `use if` condition perlc cannot evaluate at compile time (a
# package variable, -t, a call) is treated as false, with a perlc warning
# naming what it could not read. A value a short circuit skips is not
# read, so it does not warn. make test-all runs this script.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=/tmp/pt/use_if_warn
rm -rf "$ROOT"
mkdir -p "$ROOT"
check() {   # check NAME CONDITION EXPECTED-WARNING-TEXT (empty: none) EXPECTED-OUTPUT
    printf '%s\n' "use lib 'tests/lib';" "use if $2, 'E::IfFlag';" \
        'print defined &enabled ? "loaded\n" : "not\n";' > "$ROOT/$1.pl"
    ./perlc "$ROOT/$1.pl" -o "$ROOT/$1" >"$ROOT/$1.cerr" 2>&1
    w=$(grep -o 'perlc: warning: the condition of .*' "$ROOT/$1.cerr" || true)
    if [ -n "$3" ]; then
        case "$w" in
            *"uses $3, which perlc cannot evaluate at compile time; treating it as false"*) ;;
            *) echo "use_if_warn $1: expected a warning about [$3], got [$w]" >&2; exit 1 ;;
        esac
    elif [ -n "$w" ]; then
        echo "use_if_warn $1: unexpected warning [$w]" >&2; exit 1
    fi
    got=$("$ROOT/$1")
    if [ "$got" != "$4" ]; then
        echo "use_if_warn $1: ran [$got], expected [$4]" >&2; exit 1
    fi
}
check pkgvar  '$Foo::VERSION'                       '$Foo::VERSION' not
check tty     '-t STDOUT'                           '-t (a terminal test has no build-time answer)' not
check call    'foo()'                               "'foo'" not
check interp  '"$x"'                                'an interpolated string' not
check streval 'eval "1"'                            'eval of a string' not
check skipped '$^O eq "MSWin32" && $Win32::VERSION' '' not
check taken   '$^O eq "linux" || $Foo::X'           '' loaded
grep -q 'pkgvar.pl line 2' "$ROOT/pkgvar.cerr" ||
    { echo "use_if_warn: warning lacks file/line" >&2; cat "$ROOT/pkgvar.cerr" >&2; exit 1; }
echo USE_IF_WARN_OK
