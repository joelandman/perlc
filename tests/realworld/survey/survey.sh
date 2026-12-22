#!/usr/bin/env bash
# tests/realworld/survey/survey.sh [GLOB] - runtime survey of host Perl tools.
# Each case runs under perl and as a perlc binary with the same args, stdin and
# fixtures (each in its own temp dir) and compares output + exit code byte for
# byte. Not a gate: host scripts and modules vary. Cases are in cases.sh.
# Outputs stay in $SURVEY_WORK (default a fresh /tmp dir, printed at the end).
set -u
SV="$(cd "$(dirname "$0")" && pwd)"
PERLC="${PERLC:-$(cd "$SV/../../.." && pwd)/perlc}"
WORK="${SURVEY_WORK:-$(mktemp -d /tmp/perlc-survey.XXXXXX)}"
BIN="$WORK/bin"; OUT="$WORK/out"; mkdir -p "$BIN" "$OUT"
ONLY="${1:-}"
PERL_CMD="${PERL:-perl}"
export PERL5LIB=/usr/share/perl5
export HOME="$WORK/home"; mkdir -p "$HOME"

# environment gate: the #11 runtime survey is a byte-for-byte perl-vs-perlc
# comparison; a wrong oracle perl (or toolchain) would turn that into a false
# result. Fail loudly below the floor.
if ! "$SV/../../../tools/envcheck.sh" --all; then
    echo "survey aborted: environment check failed (see messages above)" >&2
    exit 1
fi
export LC_ALL=C.UTF-8 TZ=UTC COLUMNS=80 TERM=dumb
: > "$WORK/results.txt"

findscript() { for d in /usr/bin /usr/sbin "$(dirname "$(command -v perl)")"; do [ -f "$d/$1" ] && { echo "$d/$1"; return; }; done; echo "$1"; }

compile() {  # $1 script path -> echo binary path or empty
    local p="$1" b="$BIN/$(echo "$1" | tr / _)"
    if [ ! -x "$b" ] || [ "$p" -nt "$b" ] || [ "$PERLC" -nt "$b" ]; then
        timeout 300 "$PERLC" "$p" -o "$b" >"$b.cerr" 2>&1 </dev/null || { rm -f "$b"; }
    fi
    [ -x "$b" ] && echo "$b"
}

runone() {  # dir, stdin, args, cmd...
    local dir="$1" stdin="$2" args="$3"; shift 3
    ( cd "$dir" && printf '%s' "$stdin" | eval timeout 60 "$@" "$args" 2>&1; echo "[exit=$?]" )
}

# c NAME SCRIPT ARGS STDIN SETUP POST
c() {
    local name="$1" script; script="$(findscript "$2")"; local args="$3" stdin="$4" setup="${5:-}" post="${6:-}"
    [ -n "$ONLY" ] && [[ "$name" != $ONLY ]] && return
    if [ ! -f "$script" ]; then echo "missing	$name	$script" >> "$WORK/results.txt"; return; fi
    local b; b="$(compile "$script")"
    if [ -z "$b" ]; then echo "compile-fail	$name	$script" >> "$WORK/results.txt"; return; fi
    local w="$WORK/work/$name"; rm -rf "$w"; mkdir -p "$w/p" "$w/c"
    for d in p c; do ( cd "$w/$d" && eval "$setup" ) >/dev/null 2>&1; done
    { runone "$w/p" "$stdin" "$args" "$PERL_CMD" "$script"; ( cd "$w/p" && eval "$post" ) 2>&1; } > "$OUT/$name.perl"
    { runone "$w/c" "$stdin" "$args" "$b"; ( cd "$w/c" && eval "$post" ) 2>&1; } > "$OUT/$name.perlc"
    if cmp -s "$OUT/$name.perl" "$OUT/$name.perlc"; then echo "pass	$name" >> "$WORK/results.txt"
    else echo "DIFF	$name" >> "$WORK/results.txt"; fi
}

source "$SV/cases.sh"
sort "$WORK/results.txt" | awk '{print $1}' | uniq -c
grep -v '^pass' "$WORK/results.txt"
echo "work dir: $WORK"
